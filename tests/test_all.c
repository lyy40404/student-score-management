#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "types.h"
#include "utils.h"
#include "ui.h"
#include "auth.h"
#include "storage.h"
#include "student.h"
#include "score.h"
#include "stats.h"
#include "export.h"
#include "web.h"

/*
 * 不引第三方测试框架，两个宏就够：CHECK 记失败，TEST 打印用例名。
 * 退出码非 0 表示有失败，方便以后接 CI。
 */

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                      \
    do {                                                                 \
        g_checks++;                                                      \
        if (!(cond)) {                                                   \
            g_failures++;                                                \
            printf("  FAIL  line %d: %s\n", __LINE__, #cond);            \
        }                                                                \
    } while (0)

#define TEST(name) printf("[用例] %s\n", name)

static void test_utils(void)
{
    int i = 0;
    double d = 0.0;

    TEST("utils");
    CHECK(parse_int("123", &i) == 1 && i == 123);
    CHECK(parse_int("-5", &i) == 1 && i == -5);
    CHECK(parse_int("12a", &i) == 0);
    CHECK(parse_int("", &i) == 0);
    CHECK(parse_double("87.5", &d) == 1 && d == 87.5);
    CHECK(parse_double("abc", &d) == 0);
    CHECK(valid_code("32619500060") == 1);
    CHECK(valid_code("C-001") == 1);
    CHECK(valid_code("学号 01") == 0);
    CHECK(valid_name("张伟") == 1);
    CHECK(valid_name("   ") == 0);
    CHECK(is_blank("") == 1);
    CHECK(is_blank("x") == 0);
}

static void test_ui_width(void)
{
    TEST("ui_width");
    CHECK(ui_width("abc") == 3);
    CHECK(ui_width("中文") == 4);      /* 两个汉字，每个 2 列 */
    CHECK(ui_width("中文ab") == 6);
    CHECK(ui_width("") == 0);
}

static void test_types(void)
{
    StudentList list;
    Student s;
    size_t i;

    TEST("types");
    student_list_init(&list);
    for (i = 0; i < 100; i++) {
        memset(&s, 0, sizeof s);
        s.id = (int)i + 1;
        CHECK(student_list_push(&list, &s) == 0);
    }
    CHECK(list.count == 100);
    CHECK(list.items[99].id == 100);
    student_list_free(&list);
    CHECK(list.count == 0);
}

static void test_score(void)
{
    TEST("score");
    CHECK(score_final(80.0, 90.0) == 87.0);
    CHECK(score_final(100.0, 100.0) == 100.0);
    CHECK(score_final(0.0, 0.0) == 0.0);
    CHECK(score_validate(60.0, 70.0) == STATUS_OK);
    CHECK(score_validate(-1.0, 70.0) == STATUS_ERR_INVALID);
    CHECK(score_validate(60.0, 101.0) == STATUS_ERR_INVALID);
}

static void test_auth(void)
{
    Database db;
    User u;
    const User *found = NULL;
    char salt[SALT_LEN];
    char hash[HASH_LEN];

    TEST("auth");

    memset(&db, 0, sizeof db);
    user_list_init(&db.users);

    memset(&u, 0, sizeof u);
    u.id = 1;
    safe_strcpy(u.username, sizeof u.username, "admin");
    safe_strcpy(salt, sizeof salt, "a1b2c3d4");
    safe_strcpy(u.salt, sizeof u.salt, salt);
    auth_hash("admin123", salt, u.pwd_hash);
    u.role = ROLE_ADMIN;
    u.active = 1;
    CHECK(user_list_push(&db.users, &u) == 0);

    CHECK(auth_login(&db, "admin", "admin123", &found) == STATUS_OK);
    CHECK(found != NULL && found->id == 1);
    CHECK(auth_login(&db, "admin", "wrong", &found) == STATUS_ERR_AUTH);
    CHECK(auth_login(&db, "nobody", "admin123", &found) == STATUS_ERR_AUTH);

    /* 同一口令加同一盐必须得到同一哈希 */
    auth_hash("admin123", salt, hash);
    CHECK(strcmp(hash, u.pwd_hash) == 0);

    /* 改口令后旧口令失效 */
    CHECK(auth_change_password(&db, 1, "admin123", "newpass123") == STATUS_OK);
    CHECK(auth_login(&db, "admin", "admin123", &found) == STATUS_ERR_AUTH);
    CHECK(auth_login(&db, "admin", "newpass123", &found) == STATUS_OK);
    CHECK(auth_change_password(&db, 1, "newpass123", "short") == STATUS_ERR_INVALID);
    CHECK(auth_change_password(&db, 1, "admin123", "goodpass") == STATUS_ERR_AUTH);

    user_list_free(&db.users);
}

/*
 * FR-20 学生账号生命周期：新增学生自动配号、幂等播种、删生回收、缺号自愈。
 * 用内存库测，不碰 data/ 目录。
 */
static void test_auth_accounts(void)
{
    Database    db;
    Student     s;
    Class       c;
    const User *found = NULL;
    size_t      i;

    TEST("auth accounts (FR-20)");

    memset(&db, 0, sizeof db);
    class_list_init(&db.classes);
    student_list_init(&db.students);
    user_list_init(&db.users);

    memset(&c, 0, sizeof c);
    c.id = 1;
    safe_strcpy(c.name, sizeof c.name, "物联261");
    safe_strcpy(c.major, sizeof c.major, "物联网工程");
    c.grade_year = 2026;
    CHECK(class_list_push(&db.classes, &c) == 0);

    /* 空库启动：只有 admin，没有学生就没有学生账号 */
    CHECK(auth_count_missing(&db) == 0);
    auth_seed_defaults(&db);
    CHECK(db.users.count == 1);
    CHECK(auth_login(&db, "admin", "admin123", &found) == STATUS_OK);
    CHECK(found != NULL && found->role == ROLE_ADMIN);

    /* 新增学生 → 补号 → 能用学号登录 */
    memset(&s, 0, sizeof s);
    safe_strcpy(s.student_no, sizeof s.student_no, "2029555");
    safe_strcpy(s.name, sizeof s.name, "测试生");
    safe_strcpy(s.gender, sizeof s.gender, "男");
    s.class_id = 1;
    s.enroll_year = 2026;
    s.active = 1;
    CHECK(student_add(&db, &s) == STATUS_OK);
    CHECK(auth_count_missing(&db) == 1);
    CHECK(auth_ensure_account(&db, &s) == STATUS_OK);
    CHECK(auth_count_missing(&db) == 0);
    CHECK(db.users.count == 2);
    CHECK(auth_login(&db, "2029555", "123456", &found) == STATUS_OK);
    CHECK(found != NULL && found->role == ROLE_STUDENT && found->ref_id == s.id);

    /* 幂等：重复播种既不重复建号，也不把学生改过的口令冲回去 */
    CHECK(auth_change_password(&db, found->id, "123456", "mypass123") == STATUS_OK);
    auth_seed_defaults(&db);
    CHECK(db.users.count == 2);
    CHECK(auth_login(&db, "2029555", "mypass123", &found) == STATUS_OK);

    /* 停用的账号不会被播种重新激活 */
    for (i = 0; i < db.users.count; i++) {
        if (db.users.items[i].role == ROLE_STUDENT) {
            db.users.items[i].active = 0;
        }
    }
    auth_seed_defaults(&db);
    CHECK(db.users.count == 2);
    CHECK(auth_login(&db, "2029555", "mypass123", &found) == STATUS_ERR_AUTH);

    /* 删学生连带回收账号，旧学号登不进去 */
    CHECK(student_remove(&db, s.id) == STATUS_OK);
    CHECK(db.users.count == 1);
    CHECK(auth_login(&db, "2029555", "123456", &found) == STATUS_ERR_AUTH);
    CHECK(auth_remove_account(&db, s.id) == STATUS_ERR_NOT_FOUND);

    /* 学生加回来、账号被手工删掉，再次播种应自愈 */
    CHECK(student_add(&db, &s) == STATUS_OK);
    CHECK(auth_ensure_account(&db, &s) == STATUS_OK);
    CHECK(auth_remove_account(&db, s.id) == STATUS_OK);
    CHECK(auth_count_missing(&db) == 1);
    auth_seed_defaults(&db);
    CHECK(auth_count_missing(&db) == 0);
    CHECK(auth_login(&db, "2029555", "123456", &found) == STATUS_OK);

    class_list_free(&db.classes);
    student_list_free(&db.students);
    user_list_free(&db.users);
}

/* FR-21 账号管理：列表、重置口令、停用/启用、改学号同步用户名 */
static void test_auth_admin(void)
{
    Database    db;
    Student     s;
    Class       c;
    UserList    list;
    const User *found = NULL;

    TEST("auth admin (FR-21)");

    memset(&db, 0, sizeof db);
    class_list_init(&db.classes);
    student_list_init(&db.students);
    user_list_init(&db.users);

    memset(&c, 0, sizeof c);
    c.id = 1;
    safe_strcpy(c.name, sizeof c.name, "物联261");
    CHECK(class_list_push(&db.classes, &c) == 0);

    memset(&s, 0, sizeof s);
    safe_strcpy(s.student_no, sizeof s.student_no, "2029888");
    safe_strcpy(s.name, sizeof s.name, "管理测试生");
    safe_strcpy(s.gender, sizeof s.gender, "女");
    s.class_id = 1;
    s.enroll_year = 2026;
    s.active = 1;
    CHECK(student_add(&db, &s) == STATUS_OK);
    auth_seed_defaults(&db);

    /* 列表与关键字过滤 */
    user_list_init(&list);
    CHECK(auth_user_list(&db, "", &list) == STATUS_OK && list.count == 2);
    user_list_free(&list);
    user_list_init(&list);
    CHECK(auth_user_list(&db, "2029", &list) == STATUS_OK && list.count == 1);
    user_list_free(&list);

    /* 重置口令：短口令拒、无此账号拒、重置后旧口令失效 */
    CHECK(auth_reset_password(&db, 2, "short") == STATUS_ERR_INVALID);
    CHECK(auth_reset_password(&db, 999, "abc123456") == STATUS_ERR_NOT_FOUND);
    CHECK(auth_reset_password(&db, 2, "newpass123") == STATUS_OK);
    CHECK(auth_login(&db, "2029888", "123456", &found) == STATUS_ERR_AUTH);
    CHECK(auth_login(&db, "2029888", "newpass123", &found) == STATUS_OK);

    /* 停用后登不进，启用后恢复；管理员账号不许停用 */
    CHECK(auth_set_active(&db, 2, 0) == STATUS_OK);
    CHECK(auth_login(&db, "2029888", "newpass123", &found) == STATUS_ERR_AUTH);
    CHECK(auth_set_active(&db, 2, 1) == STATUS_OK);
    CHECK(auth_login(&db, "2029888", "newpass123", &found) == STATUS_OK);
    CHECK(auth_set_active(&db, 1, 0) == STATUS_ERR_STATE);
    CHECK(auth_set_active(&db, 42, 0) == STATUS_ERR_NOT_FOUND);

    /* 改学号：账号用户名跟着走，旧号登不进、新号能登 */
    safe_strcpy(s.student_no, sizeof s.student_no, "2029889");
    CHECK(student_update(&db, &s) == STATUS_OK);
    CHECK(auth_login(&db, "2029888", "newpass123", &found) == STATUS_ERR_AUTH);
    CHECK(auth_login(&db, "2029889", "newpass123", &found) == STATUS_OK);

    /* 新学号撞上已有账号时拒绝同步 */
    CHECK(auth_rename_student_account(&db, s.id, "admin") == STATUS_ERR_DUPLICATE);

    class_list_free(&db.classes);
    student_list_free(&db.students);
    user_list_free(&db.users);
}

/*
 * 搭一个最小数据集：1 个班级、3 名学生、2 门课、若干成绩。
 * 供 stats 与 export 的测试共用，避免每个用例都重写一遍。
 *
 * 【注意】调用前必须先清空目录，否则会读到上一次测试留下的数据，
 * 断言的数量就全错了。clean_fixture_dir 负责这件事。
 *
 * 成绩设计（BR-01：总评 = 平时*0.3 + 期末*0.7）：
 *   学生1 C001 平时80 期末90 → 87.0
 *   学生1 C002 平时78 期末85 → 82.9
 *   学生2 C001 平时60 期末55 → 56.5   不及格
 *   学生3 C001 平时95 期末96 → 95.7   优秀
 *
 * 学生1 加权平均 = (87.0*5 + 82.9*4) / 9 = 77.62
 * 学生2 只有 C001 一门 → 56.5
 * 学生3 只有 C001 一门 → 95.7
 */

/* 清空 fixture 目录下的数据文件，保证每次测试从空库开始 */
static void clean_fixture_dir(void)
{
    static const char *files[] = {
        "classes.tsv", "students.tsv", "courses.tsv",
        "scores.tsv", "users.tsv"
    };
    char  path[PATH_LEN];
    size_t i;

    for (i = 0; i < sizeof files / sizeof files[0]; i++) {
        snprintf(path, sizeof path, "build/test_fixture/%s", files[i]);
        remove(path);
    }
}

static void build_fixture(Database *db)
{
    Class   c;
    Student s;
    Course  co;
    Score   sc;

    memset(&c, 0, sizeof c);
    c.id = 1;
    safe_strcpy(c.name, sizeof c.name, "物联261");
    safe_strcpy(c.major, sizeof c.major, "物联网工程");
    c.grade_year = 2026;
    safe_strcpy(c.advisor, sizeof c.advisor, "王力");
    class_list_push(&db->classes, &c);

    memset(&s, 0, sizeof s);
    s.id = 1;
    safe_strcpy(s.student_no, sizeof s.student_no, "32619500001");
    safe_strcpy(s.name, sizeof s.name, "张伟");
    safe_strcpy(s.gender, sizeof s.gender, "男");
    s.class_id = 1;
    s.enroll_year = 2026;
    s.active = 1;
    student_list_push(&db->students, &s);

    s.id = 2;
    safe_strcpy(s.student_no, sizeof s.student_no, "32619500002");
    safe_strcpy(s.name, sizeof s.name, "李娜");
    safe_strcpy(s.gender, sizeof s.gender, "女");
    student_list_push(&db->students, &s);

    s.id = 3;
    safe_strcpy(s.student_no, sizeof s.student_no, "32619500003");
    safe_strcpy(s.name, sizeof s.name, "王芳");
    safe_strcpy(s.gender, sizeof s.gender, "女");
    student_list_push(&db->students, &s);

    memset(&co, 0, sizeof co);
    co.id = 1;
    safe_strcpy(co.course_no, sizeof co.course_no, "C001");
    safe_strcpy(co.name, sizeof co.name, "高等数学");
    co.credit = 5.0;
    co.hours = 80;
    safe_strcpy(co.term, sizeof co.term, "2026-2027-1");
    safe_strcpy(co.teacher, sizeof co.teacher, "王力");
    co.category = CATEGORY_REQUIRED;
    course_list_push(&db->courses, &co);

    co.id = 2;
    safe_strcpy(co.course_no, sizeof co.course_no, "C002");
    safe_strcpy(co.name, sizeof co.name, "大学英语");
    co.credit = 4.0;
    co.hours = 64;
    course_list_push(&db->courses, &co);

    memset(&sc, 0, sizeof sc);
    sc.id = 1;
    sc.student_id = 1;
    sc.course_id = 1;
    sc.usual = 80.0;
    sc.exam = 90.0;
    sc.final_score = score_final(80.0, 90.0);
    safe_strcpy(sc.updated_at, sizeof sc.updated_at, "2026-12-01 10:00:00");
    score_list_push(&db->scores, &sc);

    sc.id = 2;
    sc.student_id = 1;
    sc.course_id = 2;
    sc.usual = 78.0;
    sc.exam = 85.0;
    sc.final_score = score_final(78.0, 85.0);
    score_list_push(&db->scores, &sc);

    sc.id = 3;
    sc.student_id = 2;
    sc.course_id = 1;
    sc.usual = 60.0;
    sc.exam = 55.0;
    sc.final_score = score_final(60.0, 55.0);
    score_list_push(&db->scores, &sc);

    sc.id = 4;
    sc.student_id = 3;
    sc.course_id = 1;
    sc.usual = 95.0;
    sc.exam = 96.0;
    sc.final_score = score_final(95.0, 96.0);
    score_list_push(&db->scores, &sc);
}

/* 等级换算与班级统计、排名 */
/*
 * FR-25 特殊成绩状态：缺考/违纪按 0 分计入但不计 GPA，缓考/免修整体排除，
 * 旧版 7 列 scores.tsv 要能直接读成「正常」。
 */
/* FR-22 批量录分：整批校验、整批写入，任一行不合法一条都不写 */
static void test_score_batch(void)
{
    Database    db;
    Class       c;
    Course      co;
    Student     s;
    ScoreInput  rows[40];
    size_t      bad = 0;
    char        err[160];
    int         ins = 0;
    int         upd = 0;
    Score      *sc;
    static const char *files[5] = { "classes.tsv", "students.tsv", "courses.tsv",
                                    "scores.tsv", "users.tsv" };
    char        path[PATH_LEN];
    int         i;

    TEST("score batch (FR-22)");

    for (i = 0; i < 5; i++) {
        snprintf(path, sizeof path, "build/test_batch/%s", files[i]);
        remove(path);
    }
    CHECK(db_open(&db, "build/test_batch") == STATUS_OK);

    memset(&c, 0, sizeof c);
    c.id = 1;
    safe_strcpy(c.name, sizeof c.name, "物联261");
    CHECK(class_list_push(&db.classes, &c) == 0);

    for (i = 1; i <= 40; i++) {
        memset(&s, 0, sizeof s);
        s.id = i;
        snprintf(s.student_no, sizeof s.student_no, "326195%05d", i);
        snprintf(s.name, sizeof s.name, "学生%d", i);
        safe_strcpy(s.gender, sizeof s.gender, "男");
        s.class_id = 1;
        s.enroll_year = 2026;
        s.active = 1;
        CHECK(student_list_push(&db.students, &s) == 0);
    }

    memset(&co, 0, sizeof co);
    co.id = 1;
    safe_strcpy(co.course_no, sizeof co.course_no, "C001");
    safe_strcpy(co.name, sizeof co.name, "高等数学");
    co.credit = 2.0;
    co.hours = 32;
    safe_strcpy(co.term, sizeof co.term, "2026-2027-1");
    co.category = CATEGORY_REQUIRED;
    CHECK(course_list_push(&db.courses, &co) == 0);

    CHECK(score_batch_apply(&db, 1, rows, 0, "admin", &bad, err, sizeof err,
                            &ins, &upd) == STATUS_ERR_INVALID);

    for (i = 0; i < 40; i++) {
        rows[i].student_id = i + 1;
        rows[i].usual = 80.0;
        rows[i].exam = 90.0;
        rows[i].status = SCORE_NORMAL;
    }
    CHECK(score_batch_apply(&db, 1, rows, 40, "admin", &bad, err, sizeof err,
                            &ins, &upd) == STATUS_OK);
    CHECK(ins == 40 && upd == 0);
    CHECK(db.scores.count == 40);

    CHECK(score_batch_apply(&db, 1, rows, 40, "admin", &bad, err, sizeof err,
                            &ins, &upd) == STATUS_OK);
    CHECK(ins == 0 && upd == 40);
    CHECK(db.scores.count == 40);

    /* 第 40 行填 101：整批不写，第 1 行的改动也不能落地 */
    rows[0].usual = 55.0;
    rows[39].exam = 101.0;
    CHECK(score_batch_apply(&db, 1, rows, 40, "admin", &bad, err, sizeof err,
                            &ins, &upd) == STATUS_ERR_INVALID);
    CHECK(bad == 40);
    sc = score_find(&db, 1, 1);
    CHECK(sc != NULL && sc->usual == 80.0);
    CHECK(db.scores.count == 40);

    rows[39].exam = 90.0;
    rows[1].student_id = rows[0].student_id;
    CHECK(score_batch_apply(&db, 1, rows, 40, "admin", &bad, err, sizeof err,
                            &ins, &upd) == STATUS_ERR_INVALID);
    CHECK(bad == 2);

    rows[1].student_id = 2;
    rows[39].student_id = 99;
    CHECK(score_batch_apply(&db, 1, rows, 40, "admin", &bad, err, sizeof err,
                            &ins, &upd) == STATUS_ERR_NOT_FOUND);
    CHECK(bad == 40);

    rows[39].student_id = 40;
    rows[39].usual = 0.0;
    rows[39].exam = 0.0;
    rows[39].status = SCORE_ABSENT;
    CHECK(score_batch_apply(&db, 1, rows, 40, "admin", &bad, err, sizeof err,
                            &ins, &upd) == STATUS_OK);
    sc = score_find(&db, 40, 1);
    CHECK(sc != NULL && sc->status == SCORE_ABSENT && sc->final_score == 0.0);

    CHECK(score_batch_apply(&db, 99, rows, 40, "admin", &bad, err, sizeof err,
                            &ins, &upd) == STATUS_ERR_NOT_FOUND);

    db_close(&db);
}

static void test_score_status(void)
{
    Database    db;
    Database    db2;
    Class       c;
    Student     s;
    Course      co;
    CourseStats cos;
    Score      *sc;
    double      w = 0.0;
    double      g = 0.0;
    FILE       *fp;
    static const char *files[5] = { "classes.tsv", "students.tsv", "courses.tsv",
                                    "scores.tsv", "users.tsv" };
    char        path[PATH_LEN];
    int         i;

    TEST("score status (FR-25)");

    for (i = 0; i < 5; i++) {
        snprintf(path, sizeof path, "build/test_status/%s", files[i]);
        remove(path);
    }

    CHECK(db_open(&db, "build/test_status") == STATUS_OK);

    memset(&c, 0, sizeof c);
    c.id = 1;
    safe_strcpy(c.name, sizeof c.name, "物联261");
    CHECK(class_list_push(&db.classes, &c) == 0);

    for (i = 1; i <= 3; i++) {
        memset(&s, 0, sizeof s);
        s.id = i;
        snprintf(s.student_no, sizeof s.student_no, "3261950000%d", i);
        snprintf(s.name, sizeof s.name, "学生%d", i);
        safe_strcpy(s.gender, sizeof s.gender, "男");
        s.class_id = 1;
        s.enroll_year = 2026;
        s.active = 1;
        CHECK(student_list_push(&db.students, &s) == 0);
    }

    memset(&co, 0, sizeof co);
    co.id = 1;
    safe_strcpy(co.course_no, sizeof co.course_no, "C001");
    safe_strcpy(co.name, sizeof co.name, "高等数学");
    co.credit = 4.0;
    co.hours = 64;
    safe_strcpy(co.term, sizeof co.term, "2026-2027-1");
    co.category = CATEGORY_REQUIRED;
    CHECK(course_list_push(&db.courses, &co) == 0);

    /* 状态文字与合法性 */
    CHECK(strcmp(score_status_text(SCORE_NORMAL), "正常") == 0);
    CHECK(strcmp(score_status_text(SCORE_ABSENT), "缺考") == 0);
    CHECK(strcmp(score_status_text(SCORE_DEFERRED), "缓考") == 0);
    CHECK(strcmp(score_status_text(SCORE_EXEMPT), "免修") == 0);
    CHECK(strcmp(score_status_text(SCORE_CHEAT), "违纪") == 0);
    CHECK(score_status_valid(0) && score_status_valid(4));
    CHECK(!score_status_valid(5) && !score_status_valid(-1));

    /* 正常 90 分；缺考；缓考各一条 */
    CHECK(score_set_full(&db, 1, 1, 90.0, 90.0, SCORE_NORMAL, "admin", 0) == STATUS_OK);
    CHECK(score_set_full(&db, 2, 1, 88.0, 92.0, SCORE_ABSENT, "admin", 0) == STATUS_OK);
    CHECK(score_set_full(&db, 3, 1, 70.0, 80.0, SCORE_DEFERRED, "admin", 0) == STATUS_OK);

    /* 非正常状态不保留原始分，避免导出与统计出现自相矛盾的 0 分 */
    sc = score_find(&db, 2, 1);
    CHECK(sc != NULL && sc->status == SCORE_ABSENT);
    CHECK(sc != NULL && sc->usual == 0.0 && sc->exam == 0.0);
    CHECK(sc != NULL && sc->final_score == 0.0);
    CHECK(sc != NULL && strcmp(sc->updated_by, "admin") == 0);

    /* 非法状态被拒 */
    CHECK(score_set_full(&db, 1, 1, 90.0, 90.0, 9, "admin", 0) == STATUS_ERR_INVALID);
    CHECK(score_set_full(&db, 1, 1, 90.0, 90.0, -1, "admin", 0) == STATUS_ERR_INVALID);

    /* 课程统计：缺考计入（按 0 分），缓考不计入 */
    CHECK(stats_course(&db, 1, &cos, NULL) == STATUS_OK);
    CHECK(cos.count == 2);
    CHECK(cos.average > 44.9 && cos.average < 45.1);
    CHECK(cos.pass_rate > 0.49 && cos.pass_rate < 0.51);
    CHECK(cos.distribution[0] == 1);      /* 缺考落到 <60 */
    CHECK(cos.distribution[4] == 1);      /* 90 分优秀 */

    /* GPA：缺考计 0 分但不计绩点；只有缓考的学生整体排除 */
    CHECK(stats_student_gpa(&db, 2, &w, &g, NULL) == STATUS_OK);
    CHECK(w == 0.0 && g == 0.0);
    CHECK(stats_student_gpa(&db, 3, &w, &g, NULL) == STATUS_ERR_NOT_FOUND);
    {
        ClassStats cs2;

        CHECK(stats_class(&db, 1, &cs2, NULL) == STATUS_OK);
        CHECK(cs2.count == 2);            /* 缓考的学生不参与班级统计 */
    }

    /* 落盘再读回：状态与修改人不能丢 */
    CHECK(db_save(&db) == STATUS_OK);
    db_close(&db);

    CHECK(db_open(&db2, "build/test_status") == STATUS_OK);
    CHECK(db2.scores.count == 3);
    sc = score_find(&db2, 2, 1);
    CHECK(sc != NULL && sc->status == SCORE_ABSENT);
    CHECK(sc != NULL && strcmp(sc->updated_by, "admin") == 0);
    db_close(&db2);

    /* 兼容 v1：7 列的旧文件读成「正常」，不因缺列被丢弃 */
    snprintf(path, sizeof path, "build/test_status/scores.tsv");
    fp = fopen(path, "w");
    CHECK(fp != NULL);
    if (fp != NULL) {
        fputs("#v1|score\n", fp);
        fputs("#id|student_id|course_id|usual|exam|final|updated_at\n", fp);
        fputs("1|1|1|80.00|90.00|87.0|2026-12-01 10:00:00\n", fp);
        fclose(fp);
    }
    CHECK(db_open(&db2, "build/test_status") == STATUS_OK);
    CHECK(db2.scores.count == 1);
    CHECK(db2.scores.items[0].status == SCORE_NORMAL);
    CHECK(db2.scores.items[0].updated_by[0] == '\0');
    CHECK(db2.scores.items[0].final_score == 87.0);
    db_close(&db2);
}

static void test_stats(void)
{
    Database    db;
    ClassStats  cs;
    CourseStats cos;
    StudentRank ranks[8];
    size_t      n = 0;

    TEST("stats");

    /* 正常路径：五个等级边界（AC-53） */
    CHECK(strcmp(score_grade_text(90.0), "优秀") == 0);
    CHECK(strcmp(score_grade_text(89.9), "良好") == 0);
    CHECK(strcmp(score_grade_text(80.0), "良好") == 0);
    CHECK(strcmp(score_grade_text(79.9), "中等") == 0);
    CHECK(strcmp(score_grade_text(70.0), "中等") == 0);
    CHECK(strcmp(score_grade_text(69.9), "及格") == 0);
    CHECK(strcmp(score_grade_text(60.0), "及格") == 0);
    /* 错误路径：不及格与异常值 */
    CHECK(strcmp(score_grade_text(59.9), "不及格") == 0);
    CHECK(strcmp(score_grade_text(0.0), "不及格") == 0);
    CHECK(strcmp(score_grade_text(-1.0), "不及格") == 0);

    /* 正常路径：课程统计（AC-22） */
    clean_fixture_dir();
    CHECK(db_open(&db, "build/test_fixture") == STATUS_OK);
    build_fixture(&db);

    CHECK(stats_course(&db, 1, &cos, NULL) == STATUS_OK);
    CHECK(cos.count == 3);
    CHECK(cos.highest == 95.7);
    CHECK(cos.lowest == 56.5);
    CHECK(cos.distribution[0] == 1);      /* <60 一人 */
    CHECK(cos.distribution[4] == 1);      /* 90+ 一人 */
    CHECK(cos.pass_rate > 0.66 && cos.pass_rate < 0.67);

    /* 错误路径：没有成绩的课程返回 NOT_FOUND（AC-43 不除零） */
    CHECK(stats_course(&db, 99, &cos, NULL) == STATUS_ERR_NOT_FOUND);
    CHECK(stats_course(NULL, 1, &cos, NULL) == STATUS_ERR_INVALID);

    /* 正常路径：班级整体统计（AC-57） */
    CHECK(stats_class(&db, 1, &cs, NULL) == STATUS_OK);
    CHECK(cs.count == 3);                 /* 三人都有成绩 */
    CHECK(cs.highest == 95.7);
    CHECK(cs.lowest == 56.5);
    CHECK(cs.count > 0);

    /* 错误路径：空库返回 NOT_FOUND，不返回一堆 0 */
    {
        Database empty;
        clean_fixture_dir();
        CHECK(db_open(&empty, "build/test_fixture") == STATUS_OK);
        CHECK(stats_class(&empty, 1, &cs, NULL) == STATUS_ERR_NOT_FOUND);
        db_close(&empty);
    }

    /* 正常路径：班级排名按加权平均降序，名次连续（AC-26） */
    CHECK(stats_class_rank(&db, 1, ranks, 8, &n, NULL) == STATUS_OK);
    CHECK(n == 3);
    CHECK(ranks[0].rank == 1);
    CHECK(ranks[0].weighted_average > ranks[1].weighted_average);
    CHECK(ranks[1].weighted_average > ranks[2].weighted_average);
    CHECK(ranks[2].rank == 3);

    /* 错误路径：班级不存在时无人参与排名 */
    CHECK(stats_class_rank(&db, 99, ranks, 8, &n, NULL) != STATUS_OK);

    /*
     * FR-23 学期维度：下面这门课属于 2026-2027-2，学生 1 拿 100 分。
     * 传学期时只算该学期的课，不传时与原来一致。
     */
    {
        Course co2;
        Score  sc2;
        double w_all = 0.0;
        double g_all = 0.0;
        double w = 0.0;
        double g = 0.0;

        memset(&co2, 0, sizeof co2);
        co2.id = 9;
        safe_strcpy(co2.course_no, sizeof co2.course_no, "C900");
        safe_strcpy(co2.name, sizeof co2.name, "下学期的课");
        co2.credit = 3.0;
        co2.hours = 48;
        safe_strcpy(co2.term, sizeof co2.term, "2026-2027-2");
        co2.category = CATEGORY_REQUIRED;
        CHECK(course_list_push(&db.courses, &co2) == 0);

        memset(&sc2, 0, sizeof sc2);
        sc2.id = 99;
        sc2.student_id = 1;
        sc2.course_id = 9;
        sc2.usual = 100.0;
        sc2.exam = 100.0;
        sc2.final_score = 100.0;
        CHECK(score_list_push(&db.scores, &sc2) == 0);

        /* 不传学期：与加学期之前一样，两学期的课一起算 */
        CHECK(stats_student_gpa(&db, 1, &w_all, &g_all, NULL) == STATUS_OK);
        /* 只算第一学期：那门 100 分的课被排除，加权分应当更低 */
        CHECK(stats_student_gpa(&db, 1, &w, &g, "2026-2027-1") == STATUS_OK);
        CHECK(w < w_all);
        /* 只算第二学期：只有那一门 100 分 */
        CHECK(stats_student_gpa(&db, 1, &w, &g, "2026-2027-2") == STATUS_OK);
        CHECK(w > 99.0 && w <= 100.0 + 1e-9);

        /* 课程不在指定学期时按"没有数据"处理，而不是悄悄算成全学期 */
        CHECK(stats_course(&db, 1, &cos, "2026-2027-1") == STATUS_OK);
        CHECK(stats_course(&db, 1, &cos, "2026-2027-2") == STATUS_ERR_NOT_FOUND);
        CHECK(stats_course(&db, 9, &cos, "2026-2027-2") == STATUS_OK);
        CHECK(cos.count == 1 && cos.average == 100.0);

        /* 班级统计与排名同样按学期收窄 */
        CHECK(stats_class(&db, 1, &cs, "2026-2027-2") == STATUS_OK);
        CHECK(cs.count == 1);
        CHECK(stats_class_rank(&db, 1, ranks, 8, &n, "2026-2027-2") == STATUS_OK);
        CHECK(n == 1 && ranks[0].student_id == 1);
    }

    db_close(&db);
}

/* 三个导出函数 */
static void test_export(void)
{
    Database db;
    char     path[PATH_LEN];

    TEST("export");

    clean_fixture_dir();
    remove("build/test_fixture/report_32619500001.html");
    remove("build/test_fixture/course_C001.csv");
    remove("build/test_fixture/class_1.html");

    CHECK(db_open(&db, "build/test_fixture") == STATUS_OK);
    build_fixture(&db);
    /* db_save 内部会 sc_mkdir 建目录，导出文件才有地方写 */
    CHECK(db_save(&db) == STATUS_OK);

    /* 正常路径：学生成绩单（AC-59） */
    db_data_path(&db, "report_32619500001.html", path, sizeof path);
    remove(path);                        /* 先删干净，确保读到的是本次导出的 */
    CHECK(export_student_report(&db, 1, path, NULL) == STATUS_OK);
    {
        FILE *fp = fopen(path, "r");
        char  buf[512];
        int   found_charset = 0;

        CHECK(fp != NULL);
        if (fp != NULL) {
            /* 必须含 charset，否则浏览器按 GBK 解码（任务包 C-5） */
            /*
             * 【注意】导出函数写的是 charset="utf-8"（等号后带引号），
             * 所以搜索串必须带引号，否则 strstr 匹配不上。
             */
            while (fgets(buf, sizeof buf, fp) != NULL) {
                if (strstr(buf, "charset=\"utf-8\"") != NULL) {
                    found_charset = 1;
                    break;
                }
            }
            fclose(fp);
        }
        CHECK(found_charset == 1);
    }

    /* 正常路径：课程成绩 CSV（AC-60） */
    db_data_path(&db, "course_C001.csv", path, sizeof path);
    CHECK(export_course_csv(&db, 1, path, NULL) == STATUS_OK);
    {
        FILE *fp = fopen(path, "r");
        char  buf[512];
        CHECK(fp != NULL);
        if (fp != NULL) {
            /* 首行必须是表头 */
            CHECK(fgets(buf, sizeof buf, fp) != NULL);
            CHECK(strstr(buf, "学号") != NULL);
            CHECK(strstr(buf, "总评") != NULL);
            /* 数据行按总评降序（AC-55） */
            {
                double prev = 200.0;
                int    rows = 0;
                while (fgets(buf, sizeof buf, fp) != NULL) {
                    char  *p = strrchr(buf, ',');
                    double v;
                    if (p == NULL) {
                        continue;
                    }
                    /* 倒数第二个字段是总评 */
                    *p = '\0';
                    p = strrchr(buf, ',');
                    if (p == NULL) {
                        continue;
                    }
                    v = atof(p + 1);
                    CHECK(v <= prev);   /* 不递增即为降序 */
                    prev = v;
                    rows++;
                }
                CHECK(rows == 3);
            }
            fclose(fp);
        }
    }

    /* 正常路径：班级排名 HTML（AC-61） */
    db_data_path(&db, "class_1.html", path, sizeof path);
    CHECK(export_class_rank_html(&db, 1, path, NULL) == STATUS_OK);

    /* 错误路径：不存在的 id 返回 NOT_FOUND */
    db_data_path(&db, "report_none.html", path, sizeof path);
    CHECK(export_student_report(&db, 99, path, NULL) == STATUS_ERR_NOT_FOUND);
    db_data_path(&db, "course_none.csv", path, sizeof path);
    CHECK(export_course_csv(&db, 99, path, NULL) == STATUS_ERR_NOT_FOUND);
    db_data_path(&db, "class_none.html", path, sizeof path);
    CHECK(export_class_rank_html(&db, 99, path, NULL) == STATUS_ERR_NOT_FOUND);

    /* 错误路径：参数为空 */
    CHECK(export_student_report(NULL, 1, "x.html", NULL) == STATUS_ERR_INVALID);
    CHECK(export_course_csv(&db, 1, NULL, NULL) == STATUS_ERR_INVALID);

    /* FR-23：学期后缀只在该学期导出时追加，不传学期文件名保持原样 */
    {
        char n[PATH_LEN];

        export_name_with_term("report_32619500001.html", NULL, n, sizeof n);
        CHECK(strcmp(n, "report_32619500001.html") == 0);
        export_name_with_term("report_32619500001.html", "", n, sizeof n);
        CHECK(strcmp(n, "report_32619500001.html") == 0);
        export_name_with_term("report_32619500001.html", "2026-2027-1", n, sizeof n);
        CHECK(strcmp(n, "report_32619500001_2026-2027-1.html") == 0);
        export_name_with_term("class_1.html", "2026-2027-2", n, sizeof n);
        CHECK(strcmp(n, "class_1_2026-2027-2.html") == 0);
    }

    /* FR-23：按学期导出时，没有该学期成绩的班级返回 NOT_FOUND（fixture 全是第一学期） */
    {
        char p2[PATH_LEN];

        db_data_path(&db, "class_term.html", p2, sizeof p2);
        CHECK(export_class_rank_html(&db, 1, p2, "2026-2027-2") == STATUS_ERR_NOT_FOUND);
        CHECK(export_class_rank_html(&db, 1, p2, "2026-2027-1") == STATUS_OK);
    }

    /* db_data_path 正常拼接 */
    db_data_path(&db, "audit.log", path, sizeof path);
    CHECK(strstr(path, "audit.log") != NULL);
    CHECK(strstr(path, "test_fixture") != NULL);

    db_close(&db);
}

static void test_storage_roundtrip(void)
{
    Database db;
    Database db2;
    Class c;
    Student s;
    Course co;
    Score sc;

    TEST("storage roundtrip");

    remove("build/test_data/classes.tsv");
    remove("build/test_data/students.tsv");
    remove("build/test_data/courses.tsv");
    remove("build/test_data/scores.tsv");
    remove("build/test_data/users.tsv");

    CHECK(db_open(&db, "build/test_data") == STATUS_OK);
    CHECK(db.classes.count == 0);

    memset(&c, 0, sizeof c);
    c.id = 1;
    safe_strcpy(c.name, sizeof c.name, "物联261");
    safe_strcpy(c.major, sizeof c.major, "物联网工程");
    c.grade_year = 2026;
    safe_strcpy(c.advisor, sizeof c.advisor, "王力");
    CHECK(class_list_push(&db.classes, &c) == 0);

    memset(&s, 0, sizeof s);
    s.id = 1;
    safe_strcpy(s.student_no, sizeof s.student_no, "32619500001");
    safe_strcpy(s.name, sizeof s.name, "张伟");
    safe_strcpy(s.gender, sizeof s.gender, "男");
    s.class_id = 1;
    s.enroll_year = 2026;
    s.active = 1;
    CHECK(student_list_push(&db.students, &s) == 0);

    memset(&co, 0, sizeof co);
    co.id = 1;
    safe_strcpy(co.course_no, sizeof co.course_no, "C001");
    safe_strcpy(co.name, sizeof co.name, "高等数学");
    co.credit = 5.0;
    co.hours = 80;
    safe_strcpy(co.term, sizeof co.term, "2026-2027-1");
    safe_strcpy(co.teacher, sizeof co.teacher, "王力");
    co.category = CATEGORY_REQUIRED;
    CHECK(course_list_push(&db.courses, &co) == 0);

    memset(&sc, 0, sizeof sc);
    sc.id = 1;
    sc.student_id = 1;
    sc.course_id = 1;
    sc.usual = 80.0;
    sc.exam = 90.0;
    sc.final_score = score_final(80.0, 90.0);
    safe_strcpy(sc.updated_at, sizeof sc.updated_at, "2026-12-01 10:00:00");
    CHECK(score_list_push(&db.scores, &sc) == 0);

    CHECK(db_save(&db) == STATUS_OK);
    db_close(&db);

    CHECK(db_open(&db2, "build/test_data") == STATUS_OK);
    CHECK(db2.classes.count == 1);
    CHECK(db2.students.count == 1);
    CHECK(db2.courses.count == 1);
    CHECK(db2.scores.count == 1);
    CHECK(strcmp(db2.classes.items[0].name, "物联261") == 0);
    CHECK(strcmp(db2.students.items[0].name, "张伟") == 0);
    CHECK(strcmp(db2.courses.items[0].name, "高等数学") == 0);
    CHECK(db2.scores.items[0].final_score == 87.0);
    db_close(&db2);
}

/*
 * Web 层纯函数：JSON 转义、错误码映射、URL 解码、路径穿越防护。
 * 这三类是最容易出错又最容易测的部分，接口层本身靠脚本走查。
 */
static void test_web(void)
{
    char buf[128];

    TEST("web");

    /* JSON 转义：引号、反斜杠、换行必须转义；中文原样保留 */
    web_json_escape("a\"b", buf, sizeof buf);
    CHECK(strcmp(buf, "a\\\"b") == 0);
    web_json_escape("a\\b", buf, sizeof buf);
    CHECK(strcmp(buf, "a\\\\b") == 0);
    web_json_escape("a\nb", buf, sizeof buf);
    CHECK(strcmp(buf, "a\\nb") == 0);
    web_json_escape("中文", buf, sizeof buf);
    CHECK(strcmp(buf, "中文") == 0);
    web_json_escape("", buf, sizeof buf);
    CHECK(strcmp(buf, "") == 0);

    /* Status -> HTTP / 错误码 */
    CHECK(web_status_http(STATUS_OK) == 200);
    CHECK(web_status_http(STATUS_ERR_INVALID) == 400);
    CHECK(web_status_http(STATUS_ERR_NOT_FOUND) == 404);
    CHECK(web_status_http(STATUS_ERR_DUPLICATE) == 409);
    CHECK(web_status_http(STATUS_ERR_AUTH) == 401);
    CHECK(web_status_http(STATUS_ERR_STATE) == 409);
    CHECK(strcmp(web_status_code(STATUS_ERR_DUPLICATE), "DUPLICATE") == 0);
    CHECK(strcmp(web_status_code(STATUS_ERR_AUTH), "AUTH") == 0);

    /* URL 解码 */
    CHECK(web_url_decode("a%20b", buf, sizeof buf) == 1);
    CHECK(strcmp(buf, "a b") == 0);
    CHECK(web_url_decode("%E5%BC%A0", buf, sizeof buf) == 1);
    CHECK(strcmp(buf, "张") == 0);
    CHECK(web_url_decode("%zz", buf, sizeof buf) == 0);
    CHECK(web_url_decode("a+b", buf, sizeof buf) == 1);
    CHECK(strcmp(buf, "a b") == 0);

    /* 路径穿越防护 */
    CHECK(web_path_safe("report_32619500001.html") == 1);
    CHECK(web_path_safe("course_C001.csv") == 1);
    CHECK(web_path_safe("../../etc/passwd") == 0);
    CHECK(web_path_safe("..\\windows\\win.ini") == 0);
    CHECK(web_path_safe("sub/dir") == 0);
    CHECK(web_path_safe("") == 0);
    CHECK(web_path_safe("C:secret") == 0);
}

int main(void)
{
    printf("=== 单元测试 ===\n");
    test_utils();
    test_ui_width();
    test_types();
    test_score();
    test_score_status();
    test_score_batch();
    test_auth();
    test_auth_accounts();
    test_auth_admin();
    test_stats();
    test_export();
    test_storage_roundtrip();
    test_web();

    printf("\n检查 %d 项，失败 %d 项。\n", g_checks, g_failures);
    return (g_failures == 0) ? 0 : 1;
}
