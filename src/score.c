#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "score.h"
#include "student.h"
#include "course.h"
#include "utils.h"

/* 模块负责人：组员 C */

static int next_id(const Database *db)
{
    int max = 0;
    size_t i;

    for (i = 0; i < db->scores.count; i++) {
        if (db->scores.items[i].id > max) {
            max = db->scores.items[i].id;
        }
    }
    return max + 1;
}

double score_final(double usual, double exam)
{
    double v = usual * USUAL_WEIGHT + exam * EXAM_WEIGHT;
    long rounded = (long)(v * 10.0 + 0.5);
    return (double)rounded / 10.0;
}

Status score_validate(double usual, double exam)
{
    if (usual != usual || exam != exam) {   /* NaN 自比较为假 */
        return STATUS_ERR_INVALID;
    }
    if (usual < SCORE_MIN || usual > SCORE_MAX) {
        return STATUS_ERR_INVALID;
    }
    if (exam < SCORE_MIN || exam > SCORE_MAX) {
        return STATUS_ERR_INVALID;
    }
    return STATUS_OK;
}

const char *score_status_text(int status)
{
    switch (status) {
    case SCORE_ABSENT:   return "缺考";
    case SCORE_DEFERRED: return "缓考";
    case SCORE_EXEMPT:   return "免修";
    case SCORE_CHEAT:    return "违纪";
    default:             return "正常";
    }
}

int score_status_valid(int status)
{
    return status >= SCORE_NORMAL && status <= SCORE_CHEAT;
}

/* 「缺考」「违纪」按 0 分参与统计，其余用真实总评 */
double score_effective(const Score *s)
{
    if (s == NULL) {
        return 0.0;
    }
    if (s->status == SCORE_ABSENT || s->status == SCORE_CHEAT) {
        return 0.0;
    }
    return s->final_score;
}

/* 缓考、免修整体排除：既不占人数，也不进平均与 GPA */
int score_counts_in_stats(const Score *s)
{
    if (s == NULL) {
        return 0;
    }
    return s->status != SCORE_DEFERRED && s->status != SCORE_EXEMPT;
}

/* GPA 只认「正常」成绩，缺考与违纪计 0 分但不计绩点 */
int score_counts_in_gpa(const Score *s)
{
    return s != NULL && s->status == SCORE_NORMAL;
}

Score *score_find(Database *db, int student_id, int course_id)
{
    size_t i;

    if (db == NULL) {
        return NULL;
    }
    for (i = 0; i < db->scores.count; i++) {
        Score *s = &db->scores.items[i];
        if (s->student_id == student_id && s->course_id == course_id) {
            return s;
        }
    }
    return NULL;
}

Status score_set(Database *db, int student_id, int course_id,
                 double usual, double exam)
{
    return score_set_full(db, student_id, course_id, usual, exam,
                          SCORE_NORMAL, NULL, 1);
}

Status score_set_full(Database *db, int student_id, int course_id,
                      double usual, double exam, int status,
                      const char *actor, int log_history)
{
    Score *exist;
    Score s;
    Status st;
    char ts[20];
    const Student *stu;
    const Course  *co;
    ScoreHistoryRow hrow;

    if (db == NULL) {
        return STATUS_ERR_INVALID;
    }
    if (!score_status_valid(status)) {
        return STATUS_ERR_INVALID;
    }
    /*
     * 非「正常」状态不存原始分：缺考/违纪按 0 分参与统计，
     * 缓考/免修整体排除，留着旧分数只会让导出和表格显示出自相矛盾的数字。
     */
    if (status != SCORE_NORMAL) {
        usual = 0.0;
        exam = 0.0;
    }
    st = score_validate(usual, exam);
    if (st != STATUS_OK) {
        return st;
    }
    stu = student_find(db, student_id);
    if (stu == NULL) {
        return STATUS_ERR_NOT_FOUND;
    }
    co = course_find(db, course_id);
    if (co == NULL) {
        return STATUS_ERR_NOT_FOUND;
    }

    /* 记旧值（FR-24）：没有记录时 oldv.status 置 -1，历史里体现为「新建」 */
    memset(&hrow, 0, sizeof hrow);
    hrow.oldv.status = -1;
    exist = score_find(db, student_id, course_id);
    if (exist != NULL) {
        hrow.oldv = *exist;
    }

    now_string(ts, sizeof ts);
    if (exist != NULL) {
        exist->usual = usual;
        exist->exam = exam;
        exist->final_score = score_final(usual, exam);
        exist->status = status;
        safe_strcpy(exist->updated_at, sizeof exist->updated_at, ts);
        safe_strcpy(exist->updated_by, sizeof exist->updated_by,
                    (actor != NULL) ? actor : "");
        if (log_history) {
            hrow.newv = *exist;
            safe_strcpy(hrow.actor, sizeof hrow.actor, (actor != NULL) ? actor : "");
            safe_strcpy(hrow.action, sizeof hrow.action, "UPDATE");
            safe_strcpy(hrow.student_no, sizeof hrow.student_no, stu->student_no);
            safe_strcpy(hrow.course_no, sizeof hrow.course_no, co->course_no);
            score_history_log(db, &hrow);
        }
        return STATUS_OK;
    }

    memset(&s, 0, sizeof s);
    s.id = next_id(db);
    s.student_id = student_id;
    s.course_id = course_id;
    s.usual = usual;
    s.exam = exam;
    s.final_score = score_final(usual, exam);
    s.status = status;
    safe_strcpy(s.updated_at, sizeof s.updated_at, ts);
    safe_strcpy(s.updated_by, sizeof s.updated_by,
                (actor != NULL) ? actor : "");
    if (score_list_push(&db->scores, &s) != 0) {
        return STATUS_ERR_MEMORY;
    }
    if (log_history) {
        hrow.newv = s;
        safe_strcpy(hrow.actor, sizeof hrow.actor, (actor != NULL) ? actor : "");
        safe_strcpy(hrow.action, sizeof hrow.action, "CREATE");
        safe_strcpy(hrow.student_no, sizeof hrow.student_no, stu->student_no);
        safe_strcpy(hrow.course_no, sizeof hrow.course_no, co->course_no);
        score_history_log(db, &hrow);
    }
    return STATUS_OK;
}

Status score_remove(Database *db, int student_id, int course_id)
{
    size_t i;

    if (db == NULL) {
        return STATUS_ERR_INVALID;
    }
    for (i = 0; i < db->scores.count; i++) {
        Score *s = &db->scores.items[i];
        if (s->student_id == student_id && s->course_id == course_id) {
            if (i + 1 < db->scores.count) {
                memmove(&db->scores.items[i], &db->scores.items[i + 1],
                        (db->scores.count - i - 1) * sizeof(Score));
            }
            db->scores.count--;
            return STATUS_OK;
        }
    }
    return STATUS_ERR_NOT_FOUND;
}

Status score_list_student(const Database *db, int student_id, ScoreList *out)
{
    size_t i;

    if (db == NULL || out == NULL) {
        return STATUS_ERR_INVALID;
    }
    for (i = 0; i < db->scores.count; i++) {
        const Score *s = &db->scores.items[i];
        if (s->student_id != student_id) {
            continue;
        }
        if (score_list_push(out, s) != 0) {
            return STATUS_ERR_MEMORY;
        }
    }
    return STATUS_OK;
}

Status score_list_course(const Database *db, int course_id, ScoreList *out)
{
    size_t i;

    if (db == NULL || out == NULL) {
        return STATUS_ERR_INVALID;
    }
    for (i = 0; i < db->scores.count; i++) {
        const Score *s = &db->scores.items[i];
        if (s->course_id != course_id) {
            continue;
        }
        if (score_list_push(out, s) != 0) {
            return STATUS_ERR_MEMORY;
        }
    }
    return STATUS_OK;
}

/*
 * 批量录入（FR-22）。
 * 先把每一行都校验一遍（学生存在、批次内不重复、分数合法），全部通过后才动数据库。
 * 这样"第 40 行填了 101"时前面 39 行不会被写进去，前端也不用自己回滚。
 */
Status score_batch_apply(Database *db, int course_id,
                         const ScoreInput *rows, size_t n, const char *actor,
                         size_t *bad_index, char *err, size_t errcap,
                         int *inserted, int *updated)
{
    size_t i;
    size_t j;
    int    ins = 0;
    int    upd = 0;
    const Course    *co;
    ScoreHistoryRow *hist;
    size_t           hn = 0;

    if (bad_index != NULL) {
        *bad_index = 0;
    }
    if (err != NULL && errcap > 0) {
        err[0] = '\0';
    }
    if (inserted != NULL) {
        *inserted = 0;
    }
    if (updated != NULL) {
        *updated = 0;
    }
    if (db == NULL || rows == NULL || n == 0) {
        if (err != NULL && errcap > 0) {
            snprintf(err, errcap, "至少提交一行");
        }
        return STATUS_ERR_INVALID;
    }
    co = course_find(db, course_id);
    if (co == NULL) {
        if (err != NULL && errcap > 0) {
            snprintf(err, errcap, "课程不存在");
        }
        return STATUS_ERR_NOT_FOUND;
    }

    /* 第一阶段：只校验，不写 */
    for (i = 0; i < n; i++) {
        const ScoreInput *r = &rows[i];

        if (student_find(db, r->student_id) == NULL) {
            if (bad_index != NULL) {
                *bad_index = i + 1;
            }
            if (err != NULL && errcap > 0) {
                snprintf(err, errcap, "学生不存在（编号 %d）", r->student_id);
            }
            return STATUS_ERR_NOT_FOUND;
        }
        for (j = 0; j < i; j++) {
            if (rows[j].student_id == r->student_id) {
                if (bad_index != NULL) {
                    *bad_index = i + 1;
                }
                if (err != NULL && errcap > 0) {
                    snprintf(err, errcap, "同一学生在本次提交里出现了两次");
                }
                return STATUS_ERR_INVALID;
            }
        }
        if (!score_status_valid(r->status)) {
            if (bad_index != NULL) {
                *bad_index = i + 1;
            }
            if (err != NULL && errcap > 0) {
                snprintf(err, errcap, "状态只能是 0~4");
            }
            return STATUS_ERR_INVALID;
        }
        if (r->status == SCORE_NORMAL &&
            score_validate(r->usual, r->exam) != STATUS_OK) {
            if (bad_index != NULL) {
                *bad_index = i + 1;
            }
            if (err != NULL && errcap > 0) {
                snprintf(err, errcap, "分数超出 0–100：平时 %.1f / 期末 %.1f",
                         r->usual, r->exam);
            }
            return STATUS_ERR_INVALID;
        }
    }

    /* 第二阶段：全部合法，开始写（历史先攒着，最后一次性追加） */
    hist = (ScoreHistoryRow *)calloc(n, sizeof *hist);
    if (hist == NULL) {
        if (err != NULL && errcap > 0) {
            snprintf(err, errcap, "内存不足");
        }
        return STATUS_ERR_MEMORY;
    }
    for (i = 0; i < n; i++) {
        const Score *old = score_find(db, rows[i].student_id, course_id);
        const Score *now;
        int          existed = (old != NULL);
        ScoreHistoryRow *h = &hist[hn];

        memset(h, 0, sizeof *h);
        h->oldv.status = -1;
        if (old != NULL) {
            h->oldv = *old;
        }
        safe_strcpy(h->actor, sizeof h->actor, (actor != NULL) ? actor : "");
        safe_strcpy(h->action, sizeof h->action, existed ? "UPDATE" : "CREATE");
        {
            const Student *stu = student_find(db, rows[i].student_id);

            safe_strcpy(h->student_no, sizeof h->student_no,
                        (stu != NULL) ? stu->student_no : "");
        }
        safe_strcpy(h->course_no, sizeof h->course_no, co->course_no);
        hn++;

        if (score_set_full(db, rows[i].student_id, course_id,
                           rows[i].usual, rows[i].exam, rows[i].status,
                           actor, 0) != STATUS_OK) {
            if (bad_index != NULL) {
                *bad_index = i + 1;
            }
            if (err != NULL && errcap > 0) {
                snprintf(err, errcap, "写入失败（内存不足）");
            }
            free(hist);
            return STATUS_ERR_MEMORY;
        }
        now = score_find(db, rows[i].student_id, course_id);
        if (now != NULL) {
            h->newv = *now;
        }
        if (existed) {
            upd++;
        } else {
            ins++;
        }
    }
    score_history_log_many(db, hist, hn);
    free(hist);

    if (inserted != NULL) {
        *inserted = ins;
    }
    if (updated != NULL) {
        *updated = upd;
    }
    return STATUS_OK;
}
