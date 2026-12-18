#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "auth.h"
#include "utils.h"

/*
 * djb2 的一个变体：从 h 继续累加整串。salt 和 password 拼在一起算，
 * 再迭代 1000 次，让单次暴力猜测的成本提高一点。
 */
static unsigned long djb2_step(const char *s, unsigned long h)
{
    while (*s != '\0') {
        h = h * 33u + (unsigned char)*s;
        s++;
    }
    return h;
}

void auth_hash(const char *password, const char *salt, char out[HASH_LEN])
{
    char buf[128];
    unsigned long h = 5381u;
    int i;

    if (out == NULL) {
        return;
    }
    snprintf(buf, sizeof buf, "%s|%s",
             (salt == NULL) ? "" : salt,
             (password == NULL) ? "" : password);
    for (i = 0; i < 1000; i++) {
        h = djb2_step(buf, h);
        h ^= (unsigned long)i * 2654435761ul;
    }
    snprintf(out, HASH_LEN, "%08lx", h & 0xfffffffful);
}

void auth_make_salt(char out[SALT_LEN])
{
    static unsigned long seq = 0;
    unsigned long v;

    if (out == NULL) {
        return;
    }
    seq++;
    v = (unsigned long)time(NULL);
    v ^= seq * 2654435761ul;
    v ^= (unsigned long)clock();
    snprintf(out, SALT_LEN, "%08lx", v & 0xfffffffful);
}

Status auth_login(const Database *db, const char *username,
                  const char *password, const User **out)
{
    size_t i;

    if (db == NULL || username == NULL || password == NULL) {
        return STATUS_ERR_INVALID;
    }
    for (i = 0; i < db->users.count; i++) {
        const User *u = &db->users.items[i];
        char hash[HASH_LEN];

        if (strcmp(u->username, username) != 0) {
            continue;
        }
        if (!u->active) {
            return STATUS_ERR_AUTH;
        }
        auth_hash(password, u->salt, hash);
        if (strcmp(hash, u->pwd_hash) != 0) {
            return STATUS_ERR_AUTH;
        }
        if (out != NULL) {
            *out = u;
        }
        return STATUS_OK;
    }
    return STATUS_ERR_AUTH;
}

Status auth_change_password(Database *db, int user_id,
                            const char *old_pwd, const char *new_pwd)
{
    size_t i;

    if (db == NULL || old_pwd == NULL || new_pwd == NULL) {
        return STATUS_ERR_INVALID;
    }
    if (strlen(new_pwd) < 6) {
        return STATUS_ERR_INVALID;
    }
    for (i = 0; i < db->users.count; i++) {
        User *u = &db->users.items[i];
        char hash[HASH_LEN];

        if (u->id != user_id) {
            continue;
        }
        auth_hash(old_pwd, u->salt, hash);
        if (strcmp(hash, u->pwd_hash) != 0) {
            return STATUS_ERR_AUTH;
        }
        auth_make_salt(u->salt);
        auth_hash(new_pwd, u->salt, u->pwd_hash);
        return STATUS_OK;
    }
    return STATUS_ERR_NOT_FOUND;
}

/* ---- 默认口令与账号播种（FR-20）---- */

static const char ADMIN_USERNAME[]  = "admin";
static const char ADMIN_PASSWORD[]  = "admin123";
static const char STUDENT_PASSWORD[] = "123456";
static const char TEACHER_PASSWORD[] = "123456";

/* 取当前最大用户编号 + 1。编号不复用，删号后新账号不会与审计日志里的旧号撞上 */
static int next_user_id(const Database *db)
{
    int    max = 0;
    size_t i;

    for (i = 0; i < db->users.count; i++) {
        if (db->users.items[i].id > max) {
            max = db->users.items[i].id;
        }
    }
    return max + 1;
}

/* 该生是否已有学生账号。认定标准：角色为学生且用户名等于学号 */
static int has_student_account(const Database *db, const Student *s)
{
    size_t i;

    for (i = 0; i < db->users.count; i++) {
        const User *u = &db->users.items[i];

        if (u->role == ROLE_STUDENT && strcmp(u->username, s->student_no) == 0) {
            return 1;
        }
    }
    return 0;
}

Status auth_ensure_account(Database *db, const Student *s)
{
    User   u;
    char   salt[SALT_LEN];
    size_t i;

    if (db == NULL || s == NULL || s->student_no[0] == '\0') {
        return STATUS_ERR_INVALID;
    }

    for (i = 0; i < db->users.count; i++) {
        User *exist = &db->users.items[i];

        if (exist->role != ROLE_STUDENT ||
            strcmp(exist->username, s->student_no) != 0) {
            continue;
        }
        /*
         * 账号已在：只校正 ref_id 就返回。
         * 不改口令、不改 active —— 管理员停用过或学生改过的口令不能被播种覆盖回去。
         */
        exist->ref_id = s->id;
        return STATUS_OK;
    }

    memset(&u, 0, sizeof u);
    u.id = next_user_id(db);
    safe_strcpy(u.username, sizeof u.username, s->student_no);
    auth_make_salt(salt);
    safe_strcpy(u.salt, sizeof u.salt, salt);
    auth_hash(STUDENT_PASSWORD, salt, u.pwd_hash);
    u.role = ROLE_STUDENT;
    u.ref_id = s->id;
    u.active = 1;

    if (user_list_push(&db->users, &u) != 0) {
        return STATUS_ERR_MEMORY;
    }
    return STATUS_OK;
}

Status auth_remove_account(Database *db, int student_id)
{
    size_t i = 0;
    int    removed = 0;

    if (db == NULL || student_id <= 0) {
        return STATUS_ERR_INVALID;
    }

    while (i < db->users.count) {
        User *u = &db->users.items[i];

        if (u->role == ROLE_STUDENT && u->ref_id == student_id) {
            if (i + 1 < db->users.count) {
                memmove(&db->users.items[i], &db->users.items[i + 1],
                        (db->users.count - i - 1) * sizeof(User));
            }
            db->users.count--;
            removed = 1;
            continue;   /* 不 i++：下一项已经挪到当前位置，顺带清掉脏数据里的重复账号 */
        }
        i++;
    }
    return removed ? STATUS_OK : STATUS_ERR_NOT_FOUND;
}

int auth_count_missing(const Database *db)
{
    size_t i;
    int    missing = 0;

    if (db == NULL) {
        return 0;
    }
    for (i = 0; i < db->students.count; i++) {
        if (!has_student_account(db, &db->students.items[i])) {
            missing++;
        }
    }
    return missing;
}

void auth_seed_defaults(Database *db)
{
    size_t i;
    char   salt[SALT_LEN];
    User   u;
    int    has_admin = 0;

    if (db == NULL) {
        return;
    }

    /*
     * 这里原来写的是「users.count > 0 就整体返回」，导致运行中新增的学生永远没有账号
     * （Web 端新增学生后调本函数补号，实际一行都没补）。改成逐项查缺：admin 缺才建，
     * 学生逐个补齐，存量缺号学生在任何一次启动时自愈。
     */
    for (i = 0; i < db->users.count; i++) {
        if (db->users.items[i].role == ROLE_ADMIN) {
            has_admin = 1;
            break;
        }
    }

    if (!has_admin) {
        memset(&u, 0, sizeof u);
        u.id = next_user_id(db);
        safe_strcpy(u.username, sizeof u.username, ADMIN_USERNAME);
        auth_make_salt(salt);
        safe_strcpy(u.salt, sizeof u.salt, salt);
        auth_hash(ADMIN_PASSWORD, salt, u.pwd_hash);
        u.role = ROLE_ADMIN;
        u.ref_id = 0;
        u.active = 1;
        user_list_push(&db->users, &u);
    }

    for (i = 0; i < db->students.count; i++) {
        auth_ensure_account(db, &db->students.items[i]);
    }

    /*
     * 教师账号按课程表的 teacher 字段播种：用户名就是任课教师姓名。
     * 只补缺，不覆盖已改的口令或停用状态；同名账号已存在时也不重复创建。
     */
    for (i = 0; i < db->courses.count; i++) {
        const char *name = db->courses.items[i].teacher;
        size_t      j;
        int         exists = 0;

        if (name[0] == '\0') {
            continue;
        }
        for (j = 0; j < db->users.count; j++) {
            const User *u = &db->users.items[j];

            if (strcmp(u->username, name) == 0) {
                exists = 1;
                break;
            }
        }
        if (exists) {
            continue;
        }
        memset(&u, 0, sizeof u);
        u.id = next_user_id(db);
        safe_strcpy(u.username, sizeof u.username, name);
        auth_make_salt(salt);
        safe_strcpy(u.salt, sizeof u.salt, salt);
        auth_hash(TEACHER_PASSWORD, salt, u.pwd_hash);
        u.role = ROLE_TEACHER;
        u.ref_id = 0;
        u.active = 1;
        user_list_push(&db->users, &u);
    }
}

/* ---- 账号管理（FR-21）---- */

Status auth_user_list(const Database *db, const char *keyword, UserList *out)
{
    size_t i;

    if (db == NULL || out == NULL) {
        return STATUS_ERR_INVALID;
    }
    for (i = 0; i < db->users.count; i++) {
        const User *u = &db->users.items[i];

        if (keyword != NULL && keyword[0] != '\0' &&
            strstr(u->username, keyword) == NULL) {
            continue;
        }
        if (user_list_push(out, u) != 0) {
            return STATUS_ERR_MEMORY;
        }
    }
    return STATUS_OK;
}

const User *auth_find_user(const Database *db, int user_id)
{
    size_t i;

    if (db == NULL) {
        return NULL;
    }
    for (i = 0; i < db->users.count; i++) {
        if (db->users.items[i].id == user_id) {
            return &db->users.items[i];
        }
    }
    return NULL;
}

/* 内部用：要改字段，所以自己拿非 const 指针，不复用 auth_find_user 的返回 */
static User *mutable_user(Database *db, int user_id)
{
    size_t i;

    for (i = 0; i < db->users.count; i++) {
        if (db->users.items[i].id == user_id) {
            return &db->users.items[i];
        }
    }
    return NULL;
}

Status auth_reset_password(Database *db, int user_id, const char *new_pwd)
{
    User *u;
    char  salt[SALT_LEN];

    if (db == NULL || new_pwd == NULL) {
        return STATUS_ERR_INVALID;
    }
    if (strlen(new_pwd) < 6) {
        return STATUS_ERR_INVALID;
    }
    u = mutable_user(db, user_id);
    if (u == NULL) {
        return STATUS_ERR_NOT_FOUND;
    }
    /* 换盐再算：同一个新口令在不同账号上的哈希也不一样 */
    auth_make_salt(salt);
    safe_strcpy(u->salt, sizeof u->salt, salt);
    auth_hash(new_pwd, salt, u->pwd_hash);
    return STATUS_OK;
}

Status auth_set_active(Database *db, int user_id, int active)
{
    User *u;

    if (db == NULL || (active != 0 && active != 1)) {
        return STATUS_ERR_INVALID;
    }
    u = mutable_user(db, user_id);
    if (u == NULL) {
        return STATUS_ERR_NOT_FOUND;
    }
    if (u->role == ROLE_ADMIN && active == 0) {
        return STATUS_ERR_STATE;        /* 停掉唯一的管理员等于把自己锁在门外 */
    }
    u->active = active;
    return STATUS_OK;
}

Status auth_rename_student_account(Database *db, int student_id, const char *new_no)
{
    size_t i;
    User  *target = NULL;

    if (db == NULL || new_no == NULL || new_no[0] == '\0') {
        return STATUS_ERR_INVALID;
    }
    for (i = 0; i < db->users.count; i++) {
        User *u = &db->users.items[i];

        if (u->role == ROLE_STUDENT && u->ref_id == student_id) {
            target = u;
            continue;
        }
        if (strcmp(u->username, new_no) == 0) {
            return STATUS_ERR_DUPLICATE;    /* 新学号被别的账号占着，宁可不改 */
        }
    }
    if (target == NULL) {
        return STATUS_OK;                   /* 本来就没账号，不用同步 */
    }
    safe_strcpy(target->username, sizeof target->username, new_no);
    return STATUS_OK;
}
