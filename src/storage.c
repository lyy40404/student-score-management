#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

#include "storage.h"
#include "utils.h"
#include "score.h"

#ifdef _WIN32
#include <direct.h>
#define sc_mkdir(path) _mkdir(path)
#else
#include <sys/stat.h>
#include <sys/types.h>
#define sc_mkdir(path) mkdir((path), 0755)
#endif

/*
 * 不用 snprintf 拼路径：编译器会把「dir 最长 259 字节 + 文件名」算成可能截断，
 * 在 -Wall 下报 -Wformat-truncation。手写拼接顺带把边界写清楚。
 */
static void join_path(char *buf, size_t cap, const char *dir, const char *name)
{
    size_t used = 0;

    if (buf == NULL || cap == 0) {
        return;
    }
    if (dir != NULL) {
        while (*dir != '\0' && used + 1 < cap) {
            buf[used++] = *dir++;
        }
    }
    if (used + 1 < cap) {
        buf[used++] = '/';
    }
    if (name != NULL) {
        while (*name != '\0' && used + 1 < cap) {
            buf[used++] = *name++;
        }
    }
    buf[used] = '\0';
}

/* 在 buf 末尾追加后缀，超长则截断 */
static void append_suffix(char *buf, size_t cap, const char *suffix)
{
    size_t len = strlen(buf);
    size_t i;

    for (i = 0; suffix[i] != '\0' && len + 1 < cap; i++) {
        buf[len++] = suffix[i];
    }
    buf[len] = '\0';
}

static void trim_line(char *line)
{
    size_t n = strlen(line);
    while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) {
        line[--n] = '\0';
    }
}

/* 按 '|' 切分，最多 max_fields 段，返回实际段数 */
static int split_fields(char *line, char *fields[], int max_fields)
{
    int n = 0;
    char *p = line;

    while (n < max_fields) {
        char *bar;
        fields[n++] = p;
        bar = strchr(p, '|');
        if (bar == NULL) {
            break;
        }
        *bar = '\0';
        p = bar + 1;
    }
    return n;
}

/* ---------------- 加载 ---------------- */

static Status load_classes(Database *db)
{
    char path[PATH_LEN];
    char line[LINE_LEN];
    char *fields[8];
    FILE *fp;
    Status st = STATUS_OK;

    join_path(path, sizeof path, db->data_dir, "classes.tsv");
    fp = fopen(path, "r");
    if (fp == NULL) {
        return (errno == ENOENT) ? STATUS_OK : STATUS_ERR_IO;
    }
    while (fgets(line, sizeof line, fp) != NULL) {
        Class c;
        int n;

        trim_line(line);
        if (line[0] == '\0' || line[0] == '#') {
            continue;
        }
        n = split_fields(line, fields, 8);
        if (n != 5) {
            continue;
        }
        memset(&c, 0, sizeof c);
        if (!parse_int(fields[0], &c.id)) {
            continue;
        }
        safe_strcpy(c.name, sizeof c.name, fields[1]);
        safe_strcpy(c.major, sizeof c.major, fields[2]);
        if (!parse_int(fields[3], &c.grade_year)) {
            c.grade_year = 0;
        }
        safe_strcpy(c.advisor, sizeof c.advisor, fields[4]);
        if (class_list_push(&db->classes, &c) != 0) {
            st = STATUS_ERR_MEMORY;
            break;
        }
    }
    fclose(fp);
    return st;
}

static Status load_students(Database *db)
{
    char path[PATH_LEN];
    char line[LINE_LEN];
    char *fields[10];
    FILE *fp;
    Status st = STATUS_OK;

    join_path(path, sizeof path, db->data_dir, "students.tsv");
    fp = fopen(path, "r");
    if (fp == NULL) {
        return (errno == ENOENT) ? STATUS_OK : STATUS_ERR_IO;
    }
    while (fgets(line, sizeof line, fp) != NULL) {
        Student s;
        int n;

        trim_line(line);
        if (line[0] == '\0' || line[0] == '#') {
            continue;
        }
        n = split_fields(line, fields, 10);
        if (n != 9) {
            continue;
        }
        memset(&s, 0, sizeof s);
        if (!parse_int(fields[0], &s.id)) {
            continue;
        }
        safe_strcpy(s.student_no, sizeof s.student_no, fields[1]);
        safe_strcpy(s.name, sizeof s.name, fields[2]);
        safe_strcpy(s.gender, sizeof s.gender, fields[3]);
        if (!parse_int(fields[4], &s.class_id)) {
            s.class_id = 0;
        }
        if (!parse_int(fields[5], &s.enroll_year)) {
            s.enroll_year = 0;
        }
        safe_strcpy(s.phone, sizeof s.phone, fields[6]);
        safe_strcpy(s.email, sizeof s.email, fields[7]);
        if (!parse_int(fields[8], &s.active)) {
            s.active = 1;
        }
        if (student_list_push(&db->students, &s) != 0) {
            st = STATUS_ERR_MEMORY;
            break;
        }
    }
    fclose(fp);
    return st;
}

static Status load_courses(Database *db)
{
    char path[PATH_LEN];
    char line[LINE_LEN];
    char *fields[9];
    FILE *fp;
    Status st = STATUS_OK;

    join_path(path, sizeof path, db->data_dir, "courses.tsv");
    fp = fopen(path, "r");
    if (fp == NULL) {
        return (errno == ENOENT) ? STATUS_OK : STATUS_ERR_IO;
    }
    while (fgets(line, sizeof line, fp) != NULL) {
        Course c;
        int n;

        trim_line(line);
        if (line[0] == '\0' || line[0] == '#') {
            continue;
        }
        n = split_fields(line, fields, 9);
        if (n != 8) {
            continue;
        }
        memset(&c, 0, sizeof c);
        if (!parse_int(fields[0], &c.id)) {
            continue;
        }
        safe_strcpy(c.course_no, sizeof c.course_no, fields[1]);
        safe_strcpy(c.name, sizeof c.name, fields[2]);
        if (!parse_double(fields[3], &c.credit)) {
            c.credit = 0.0;
        }
        if (!parse_int(fields[4], &c.hours)) {
            c.hours = 0;
        }
        safe_strcpy(c.term, sizeof c.term, fields[5]);
        safe_strcpy(c.teacher, sizeof c.teacher, fields[6]);
        if (!parse_int(fields[7], &c.category)) {
            c.category = CATEGORY_REQUIRED;
        }
        if (course_list_push(&db->courses, &c) != 0) {
            st = STATUS_ERR_MEMORY;
            break;
        }
    }
    fclose(fp);
    return st;
}

static Status load_scores(Database *db)
{
    char path[PATH_LEN];
    char line[LINE_LEN];
    char *fields[9];
    FILE *fp;
    Status st = STATUS_OK;

    join_path(path, sizeof path, db->data_dir, "scores.tsv");
    fp = fopen(path, "r");
    if (fp == NULL) {
        return (errno == ENOENT) ? STATUS_OK : STATUS_ERR_IO;
    }
    while (fgets(line, sizeof line, fp) != NULL) {
        Score sc;
        int n;

        trim_line(line);
        if (line[0] == '\0' || line[0] == '#') {
            continue;
        }
        /*
         * 兼容 v1（7 列）与 v2（9 列）：列数不足时按「正常 + 无修改人」补，
         * 这样旧的 data/scores.tsv 不用转换就能直接读。
         */
        n = split_fields(line, fields, 9);
        if (n < 7) {
            continue;
        }
        memset(&sc, 0, sizeof sc);
        if (!parse_int(fields[0], &sc.id)) {
            continue;
        }
        if (!parse_int(fields[1], &sc.student_id)) {
            continue;
        }
        if (!parse_int(fields[2], &sc.course_id)) {
            continue;
        }
        if (!parse_double(fields[3], &sc.usual) ||
            !parse_double(fields[4], &sc.exam)) {
            continue;
        }
        if (n >= 8) {
            if (!parse_int(fields[7], &sc.status) ||
                !score_status_valid(sc.status)) {
                sc.status = SCORE_NORMAL;      /* 状态列坏了就当正常，不让整条记录丢失 */
            }
        }
        if (n >= 9) {
            safe_strcpy(sc.updated_by, sizeof sc.updated_by, fields[8]);
        }
        /* 非正常状态不保留分数：文件被手工改过也拉回 0，避免统计口径自相矛盾 */
        if (sc.status != SCORE_NORMAL) {
            sc.usual = 0.0;
            sc.exam = 0.0;
        }
        /* 总评以平时分和期末分为准，重新算一遍，避免文件里的旧值过期 */
        sc.final_score = score_final(sc.usual, sc.exam);
        safe_strcpy(sc.updated_at, sizeof sc.updated_at, fields[6]);
        if (score_list_push(&db->scores, &sc) != 0) {
            st = STATUS_ERR_MEMORY;
            break;
        }
    }
    fclose(fp);
    return st;
}

static Status load_users(Database *db)
{
    char path[PATH_LEN];
    char line[LINE_LEN];
    char *fields[7];
    FILE *fp;
    Status st = STATUS_OK;

    join_path(path, sizeof path, db->data_dir, "users.tsv");
    fp = fopen(path, "r");
    if (fp == NULL) {
        return (errno == ENOENT) ? STATUS_OK : STATUS_ERR_IO;
    }
    while (fgets(line, sizeof line, fp) != NULL) {
        User u;
        int n;
        int role = 0;

        trim_line(line);
        if (line[0] == '\0' || line[0] == '#') {
            continue;
        }
        n = split_fields(line, fields, 7);
        if (n != 7) {
            continue;
        }
        memset(&u, 0, sizeof u);
        if (!parse_int(fields[0], &u.id)) {
            continue;
        }
        safe_strcpy(u.username, sizeof u.username, fields[1]);
        safe_strcpy(u.salt, sizeof u.salt, fields[2]);
        safe_strcpy(u.pwd_hash, sizeof u.pwd_hash, fields[3]);
        if (!parse_int(fields[4], &role)) {
            continue;
        }
        if (role != ROLE_ADMIN && role != ROLE_STUDENT &&
            role != ROLE_TEACHER) {
            continue;
        }
        u.role = (Role)role;
        if (!parse_int(fields[5], &u.ref_id)) {
            u.ref_id = 0;
        }
        if (!parse_int(fields[6], &u.active)) {
            u.active = 1;
        }
        if (user_list_push(&db->users, &u) != 0) {
            st = STATUS_ERR_MEMORY;
            break;
        }
    }
    fclose(fp);
    return st;
}

/* ---------------- 保存 ---------------- */

/*
 * 把原文件复制为同名 .bak，只保留一份（BR-14 / AC-62）。
 *
 * 旧文件不存在就跳过（首次运行）；复制失败不阻断保存——
 * 备份是保险，不该因为它失败而导致数据写不进去。
 *
 * 按块复制而不是一次读进内存：数据文件可能很大，
 * 一次读进来会白占一份内存。
 */
static void backup_file(const char *path)
{
    char bak[PATH_LEN];
    char buf[4096];
    FILE *in;
    FILE *out;
    size_t n;

    if (path == NULL) {
        return;
    }

    /* 原文件不存在时无需备份，fopen 会失败并直接返回 */
    in = fopen(path, "rb");
    if (in == NULL) {
        return;
    }

    safe_strcpy(bak, sizeof bak, path);
    append_suffix(bak, sizeof bak, ".bak");

    out = fopen(bak, "wb");
    if (out == NULL) {
        fclose(in);
        return;                     /* 备份失败不阻断保存 */
    }

    while ((n = fread(buf, 1, sizeof buf, in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) {
            break;                  /* 写失败就放弃备份 */
        }
    }

    fclose(in);
    if (fclose(out) != 0) {
        remove(bak);                /* 备份写坏就删掉，避免留半截文件 */
    }
}

static Status finish_save(FILE *fp, const char *path, const char *tmp)
{
    if (fclose(fp) != 0) {
        remove(tmp);
        return STATUS_ERR_IO;
    }
    /* 替换原文件前先留一份备份，失败不影响后续保存 */
    backup_file(path);
    /* Windows 的 rename 不能覆盖已存在的目标，先删再加 */
    remove(path);
    if (rename(tmp, path) != 0) {
        remove(tmp);
        return STATUS_ERR_IO;
    }
    return STATUS_OK;
}

static Status save_classes(const Database *db)
{
    char path[PATH_LEN];
    char tmp[PATH_LEN];
    FILE *fp;
    size_t i;

    join_path(path, sizeof path, db->data_dir, "classes.tsv");
    safe_strcpy(tmp, sizeof tmp, path);
    append_suffix(tmp, sizeof tmp, ".tmp");
    fp = fopen(tmp, "w");
    if (fp == NULL) {
        return STATUS_ERR_IO;
    }
    fprintf(fp, "#v1|class\n");
    fprintf(fp, "#id|name|major|grade_year|advisor\n");
    for (i = 0; i < db->classes.count; i++) {
        const Class *c = &db->classes.items[i];
        fprintf(fp, "%d|%s|%s|%d|%s\n",
                c->id, c->name, c->major, c->grade_year, c->advisor);
    }
    return finish_save(fp, path, tmp);
}

static Status save_students(const Database *db)
{
    char path[PATH_LEN];
    char tmp[PATH_LEN];
    FILE *fp;
    size_t i;

    join_path(path, sizeof path, db->data_dir, "students.tsv");
    safe_strcpy(tmp, sizeof tmp, path);
    append_suffix(tmp, sizeof tmp, ".tmp");
    fp = fopen(tmp, "w");
    if (fp == NULL) {
        return STATUS_ERR_IO;
    }
    fprintf(fp, "#v1|student\n");
    fprintf(fp, "#id|student_no|name|gender|class_id|enroll_year|phone|email|active\n");
    for (i = 0; i < db->students.count; i++) {
        const Student *s = &db->students.items[i];
        fprintf(fp, "%d|%s|%s|%s|%d|%d|%s|%s|%d\n",
                s->id, s->student_no, s->name, s->gender, s->class_id,
                s->enroll_year, s->phone, s->email, s->active);
    }
    return finish_save(fp, path, tmp);
}

static Status save_courses(const Database *db)
{
    char path[PATH_LEN];
    char tmp[PATH_LEN];
    FILE *fp;
    size_t i;

    join_path(path, sizeof path, db->data_dir, "courses.tsv");
    safe_strcpy(tmp, sizeof tmp, path);
    append_suffix(tmp, sizeof tmp, ".tmp");
    fp = fopen(tmp, "w");
    if (fp == NULL) {
        return STATUS_ERR_IO;
    }
    fprintf(fp, "#v1|course\n");
    fprintf(fp, "#id|course_no|name|credit|hours|term|teacher|category\n");
    for (i = 0; i < db->courses.count; i++) {
        const Course *c = &db->courses.items[i];
        fprintf(fp, "%d|%s|%s|%.1f|%d|%s|%s|%d\n",
                c->id, c->course_no, c->name, c->credit, c->hours,
                c->term, c->teacher, c->category);
    }
    return finish_save(fp, path, tmp);
}

static Status save_scores(const Database *db)
{
    char path[PATH_LEN];
    char tmp[PATH_LEN];
    FILE *fp;
    size_t i;

    join_path(path, sizeof path, db->data_dir, "scores.tsv");
    safe_strcpy(tmp, sizeof tmp, path);
    append_suffix(tmp, sizeof tmp, ".tmp");
    fp = fopen(tmp, "w");
    if (fp == NULL) {
        return STATUS_ERR_IO;
    }
    fprintf(fp, "#v2|score\n");
    fprintf(fp,
            "#id|student_id|course_id|usual|exam|final|updated_at|status|updated_by\n");
    for (i = 0; i < db->scores.count; i++) {
        const Score *s = &db->scores.items[i];
        fprintf(fp, "%d|%d|%d|%.2f|%.2f|%.1f|%s|%d|%s\n",
                s->id, s->student_id, s->course_id,
                s->usual, s->exam, s->final_score, s->updated_at,
                s->status, s->updated_by);
    }
    return finish_save(fp, path, tmp);
}

static Status save_users(const Database *db)
{
    char path[PATH_LEN];
    char tmp[PATH_LEN];
    FILE *fp;
    size_t i;

    join_path(path, sizeof path, db->data_dir, "users.tsv");
    safe_strcpy(tmp, sizeof tmp, path);
    append_suffix(tmp, sizeof tmp, ".tmp");
    fp = fopen(tmp, "w");
    if (fp == NULL) {
        return STATUS_ERR_IO;
    }
    fprintf(fp, "#v1|user\n");
    fprintf(fp, "#id|username|salt|pwd_hash|role|ref_id|active\n");
    for (i = 0; i < db->users.count; i++) {
        const User *u = &db->users.items[i];
        fprintf(fp, "%d|%s|%s|%s|%d|%d|%d\n",
                u->id, u->username, u->salt, u->pwd_hash,
                (int)u->role, u->ref_id, u->active);
    }
    return finish_save(fp, path, tmp);
}

/* ---------------- 对外接口 ---------------- */

Status db_open(Database *db, const char *data_dir)
{
    Status st;

    if (db == NULL) {
        return STATUS_ERR_INVALID;
    }
    memset(db, 0, sizeof *db);
    safe_strcpy(db->data_dir, sizeof db->data_dir,
                (data_dir == NULL) ? "." : data_dir);

    class_list_init(&db->classes);
    student_list_init(&db->students);
    course_list_init(&db->courses);
    score_list_init(&db->scores);
    user_list_init(&db->users);

    st = load_classes(db);
    if (st != STATUS_OK) {
        return st;
    }
    st = load_students(db);
    if (st != STATUS_OK) {
        return st;
    }
    st = load_courses(db);
    if (st != STATUS_OK) {
        return st;
    }
    st = load_scores(db);
    if (st != STATUS_OK) {
        return st;
    }
    return load_users(db);
}

Status db_save(Database *db)
{
    Status st;

    if (db == NULL) {
        return STATUS_ERR_INVALID;
    }
    sc_mkdir(db->data_dir);   /* 已存在会失败，忽略即可 */

    st = save_classes(db);
    if (st != STATUS_OK) {
        return st;
    }
    st = save_students(db);
    if (st != STATUS_OK) {
        return st;
    }
    st = save_courses(db);
    if (st != STATUS_OK) {
        return st;
    }
    st = save_scores(db);
    if (st != STATUS_OK) {
        return st;
    }
    return save_users(db);
}

void db_close(Database *db)
{
    if (db == NULL) {
        return;
    }
    class_list_free(&db->classes);
    student_list_free(&db->students);
    course_list_free(&db->courses);
    score_list_free(&db->scores);
    user_list_free(&db->users);
}

/*
 * 拼接数据目录下的文件名，供导出、日志查询等模块使用。
 *
 * 复用 join_path 的理由和 storage.c 开头一致：不用 snprintf 拼路径，
 * 避免 -Wall 下的 -Wformat-truncation 警告。
 */
void db_data_path(const Database *db, const char *name, char *buf, size_t cap)
{
    if (buf == NULL || cap == 0) {
        return;
    }
    if (db == NULL) {
        buf[0] = '\0';
        return;
    }
    join_path(buf, cap, db->data_dir, name);
}

void audit_log(const Database *db, const char *actor,
               const char *action, const char *detail)
{
    char path[PATH_LEN];
    char ts[20];
    FILE *fp;

    if (db == NULL) {
        return;
    }
    join_path(path, sizeof path, db->data_dir, "audit.log");
    fp = fopen(path, "a");
    if (fp == NULL) {
        return;
    }
    now_string(ts, sizeof ts);
    fprintf(fp, "[%s] %s | %s | %s\n",
            ts,
            (actor == NULL) ? "-" : actor,
            (action == NULL) ? "-" : action,
            (detail == NULL) ? "" : detail);
    fclose(fp);
}

/* ---------------- 成绩修改留痕（FR-24） ---------------- */

/*
 * 一行历史。字段顺序与 data/score_history.tsv 的表头一致：
 * time|actor|action|student_no|course_no|old_u|old_e|old_s|new_u|new_e|new_s
 * 原先没有记录时 old_s 写 -1，读数时据此判断"这是新建"。
 */
static void history_write(const Database *db, const ScoreHistoryRow *rows,
                          size_t n)
{
    char  path[PATH_LEN];
    FILE *fp;
    char  ts[20];
    size_t i;

    if (db == NULL || rows == NULL || n == 0) {
        return;
    }
    db_data_path(db, "score_history.tsv", path, sizeof path);
    fp = fopen(path, "a");
    if (fp == NULL) {
        return;                    /* 写不了历史不打断主流程 */
    }
    if (ftell(fp) == 0) {
        fprintf(fp, "#time|actor|action|student_no|course_no"
                    "|old_usual|old_exam|old_status"
                    "|new_usual|new_exam|new_status\n");
    }
    now_string(ts, sizeof ts);
    for (i = 0; i < n; i++) {
        const ScoreHistoryRow *r = &rows[i];

        fprintf(fp, "%s|%s|%s|%s|%s|%.2f|%.2f|%d|%.2f|%.2f|%d\n",
                ts, r->actor, r->action, r->student_no, r->course_no,
                r->oldv.usual, r->oldv.exam, r->oldv.status,
                r->newv.usual, r->newv.exam, r->newv.status);
    }
    fclose(fp);
}

void score_history_log(const Database *db, const ScoreHistoryRow *row)
{
    history_write(db, row, 1);
}

void score_history_log_many(const Database *db, const ScoreHistoryRow *rows,
                            size_t n)
{
    history_write(db, rows, n);
}

Status score_history_list(const Database *db, const char *student_no,
                          const char *course_no, ScoreHistoryItem **out,
                          size_t *count)
{
    char             path[PATH_LEN];
    char             line[LINE_LEN];
    FILE            *fp;
    ScoreHistoryItem *arr = NULL;
    size_t            cap = 0;
    size_t            n = 0;

    if (db == NULL || out == NULL || count == NULL) {
        return STATUS_ERR_INVALID;
    }
    *out = NULL;
    *count = 0;

    db_data_path(db, "score_history.tsv", path, sizeof path);
    fp = fopen(path, "r");
    if (fp == NULL) {
        return STATUS_OK;          /* 没有历史文件不算错误 */
    }
    while (fgets(line, sizeof line, fp) != NULL) {
        ScoreHistoryItem it;
        char             ts[20];

        if (line[0] == '#' || line[0] == '\n' || line[0] == '\0') {
            continue;
        }
        memset(&it, 0, sizeof it);
        memset(ts, 0, sizeof ts);
        if (sscanf(line, "%19[^|]|%19[^|]|%15[^|]|%19[^|]|%19[^|]"
                         "|%lf|%lf|%d|%lf|%lf|%d",
                   ts, it.actor, it.action, it.student_no, it.course_no,
                   &it.old_usual, &it.old_exam, &it.old_status,
                   &it.new_usual, &it.new_exam, &it.new_status) != 11) {
            continue;
        }
        safe_strcpy(it.time, sizeof it.time, ts);
        if (student_no != NULL && student_no[0] != '\0' &&
            strcmp(it.student_no, student_no) != 0) {
            continue;
        }
        if (course_no != NULL && course_no[0] != '\0' &&
            strcmp(it.course_no, course_no) != 0) {
            continue;
        }
        if (n >= cap) {
            size_t            ncap = (cap == 0) ? 32 : cap * 2;
            ScoreHistoryItem *tmp = (ScoreHistoryItem *)realloc(
                arr, ncap * sizeof *tmp);

            if (tmp == NULL) {
                free(arr);
                fclose(fp);
                return STATUS_ERR_MEMORY;
            }
            arr = tmp;
            cap = ncap;
        }
        arr[n++] = it;
    }
    fclose(fp);
    *out = arr;
    *count = n;
    return STATUS_OK;
}
