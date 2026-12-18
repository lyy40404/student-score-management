#ifndef SCORE_SCORE_H
#define SCORE_SCORE_H

#include "storage.h"

/* 总评公式，四舍五入保留一位小数 */
double score_final(double usual, double exam);

/* 校验平时分与期末分是否都在 0~100 */
Status score_validate(double usual, double exam);

/* 状态文字：正常 / 缺考 / 缓考 / 免修 / 违纪；非法值按"正常"处理 */
const char *score_status_text(int status);

/* 状态是否合法（0~4） */
int score_status_valid(int status);

/*
 * 统计口径辅助（FR-25），四个统计函数与三个导出共用，
 * 保证「缺考按 0 分计入、缓考免修排除、GPA 只认正常」只在这一处定义。
 */
double score_effective(const Score *s);      /* 缺考/违纪返回 0，其余返回总评 */
int    score_counts_in_stats(const Score *s);/* 是否计入人数与平均分 */
int    score_counts_in_gpa(const Score *s);  /* 是否计入 GPA */

Score *score_find(Database *db, int student_id, int course_id);

/* 录入或覆盖：同一学生同一课程只保留一条记录 */
Status score_set(Database *db, int student_id, int course_id,
                 double usual, double exam);

/*
 * 带状态与操作人的录入（FR-25）。非「正常」状态时平时/期末强制记 0，
 * 总评也因此为 0；状态非法返回 STATUS_ERR_INVALID。
 * actor 为最后修改人账号，可为 NULL（空串）。
 * log_history 为 1 时同步写一条 score_history（FR-24）；批量录入传 0，
 * 由调用方拼好后一次性追加，避免开合文件几十次。
 */
Status score_set_full(Database *db, int student_id, int course_id,
                      double usual, double exam, int status,
                      const char *actor, int log_history);

Status score_remove(Database *db, int student_id, int course_id);

/* 批量录入的一行（FR-22） */
typedef struct {
    int    student_id;
    double usual;
    double exam;
    int    status;
} ScoreInput;

/*
 * 按课程整批录入（FR-22）。
 * 两阶段：先逐行校验，全部通过才开始写；任一行不合法整批不写，保证原子性。
 * 失败时 bad_index 返回首个出错行号（1 起）、err 写原因。
 * 成功时 inserted / updated 返回新增与覆盖的条数（可为 NULL）。
 * actor 记到 updated_by，可为 NULL。
 */
Status score_batch_apply(Database *db, int course_id,
                         const ScoreInput *rows, size_t n, const char *actor,
                         size_t *bad_index, char *err, size_t errcap,
                         int *inserted, int *updated);

/* 查询结果写入 out，调用方负责 score_list_free */
Status score_list_student(const Database *db, int student_id, ScoreList *out);
Status score_list_course(const Database *db, int course_id, ScoreList *out);

#endif /* SCORE_SCORE_H */
