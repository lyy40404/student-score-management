#ifndef SCORE_STORAGE_H
#define SCORE_STORAGE_H

#include "types.h"

/*
 * 持久化约定
 * ----------
 * 数据目录下每个实体一个文本文件，UTF-8 编码，'|' 分隔：
 *   classes.tsv  students.tsv  courses.tsv  scores.tsv  users.tsv
 * 首行写 #v1|<实体名>，第二行写 #字段列表，加载时跳过所有 '#' 开头的行。
 * 保存采用「先写 .tmp 再改名」的方式，避免写到一半断电把原文件写坏。
 * 选择文本而非 fwrite 整个结构体，是为了跨编译器/跨平台可读、可手工核对，
 * 也避开结构体内存对齐带来的不可移植问题。
 */

typedef struct {
    char        data_dir[PATH_LEN];
    ClassList   classes;
    StudentList students;
    CourseList  courses;
    ScoreList   scores;
    UserList    users;
} Database;

/* 加载全部数据；文件不存在视为空表，不算错误 */
Status db_open(Database *db, const char *data_dir);

/* 全部写回；任何一张表写失败即返回 STATUS_ERR_IO */
Status db_save(Database *db);

/* 释放所有动态数组 */
void db_close(Database *db);

/* 追加一行审计日志到 data_dir/audit.log，失败不打断主流程 */
void audit_log(const Database *db, const char *actor,
               const char *action, const char *detail);

/* 拼接数据目录下的文件名，如 db_data_path(db, "audit.log", buf, sizeof buf) */
void db_data_path(const Database *db, const char *name, char *buf, size_t cap);

/*
 * 成绩修改留痕（FR-24）
 * ----------------------
 * 独立文件 data/score_history.tsv，append-only，不参与 db_save 的全量重写——
 * 主表写失败不会让历史多一行，历史被删也不影响主数据。
 */
typedef struct {
    char   actor[CODE_LEN];
    char   action[16];        /* CREATE / UPDATE */
    char   student_no[CODE_LEN];
    char   course_no[CODE_LEN];
    Score  oldv;              /* oldv.status < 0 表示原先没有记录 */
    Score  newv;
} ScoreHistoryRow;

/* 一行历史（单条录入用）；score_set_full 内部调用 */
void score_history_log(const Database *db, const ScoreHistoryRow *row);

/* 一批历史一次性追加，避免批量录分时开合文件几十次 */
void score_history_log_many(const Database *db, const ScoreHistoryRow *rows,
                            size_t n);

/* 读历史：student_no / course_no 传 NULL 或空串表示不限；返回数组由调用方 free */
typedef struct {
    char   time[20];
    char   actor[CODE_LEN];
    char   action[16];
    char   student_no[CODE_LEN];
    char   course_no[CODE_LEN];
    double old_usual;
    double old_exam;
    int    old_status;        /* -1 表示原先没有记录 */
    double new_usual;
    double new_exam;
    int    new_status;
} ScoreHistoryItem;

Status score_history_list(const Database *db, const char *student_no,
                          const char *course_no, ScoreHistoryItem **out,
                          size_t *count);

#endif /* SCORE_STORAGE_H */
