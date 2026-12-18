#include <stdlib.h>
#include <string.h>

#include "stats.h"
#include "score.h"
#include "student.h"
#include "utils.h"

/* 模块负责人：组员 B */

/*
 * 学期过滤（FR-23）。
 * term 为空表示"全部学期"，这是加学期维度之前的原有行为，必须原样保留。
 */
static int term_matches(const char *course_term, const char *term)
{
    if (term == NULL || term[0] == '\0') {
        return 1;
    }
    return course_term != NULL && strcmp(course_term, term) == 0;
}

/* 取课程记录的 term；课程不存在时返回 NULL */
static const char *course_term_of(const Database *db, int course_id)
{
    size_t j;

    for (j = 0; j < db->courses.count; j++) {
        if (db->courses.items[j].id == course_id) {
            return db->courses.items[j].term;
        }
    }
    return NULL;
}

/* 分数段：<60 / 60-69 / 70-79 / 80-89 / 90-100 */
static int score_bucket(double score)
{
    if (score < 60.0) {
        return 0;
    }
    if (score < 70.0) {
        return 1;
    }
    if (score < 80.0) {
        return 2;
    }
    if (score < 90.0) {
        return 3;
    }
    return 4;
}

int score_gpa_point(double score)
{
    if (score >= 90.0) return 40;
    if (score >= 85.0) return 37;
    if (score >= 82.0) return 33;
    if (score >= 78.0) return 30;
    if (score >= 75.0) return 27;
    if (score >= 72.0) return 23;
    if (score >= 68.0) return 20;
    if (score >= 64.0) return 15;
    if (score >= 60.0) return 10;
    return 0;
}

/*
 * 总评转等级文字，按 BR-13：优秀 >=90，良好 80~89.9，中等 70~79.9，
 * 及格 60~69.9，不及格 <60。
 *
 * 返回静态字符串，调用方只读，不要 free。
 * 边界用 >= 判断：90.0 属于优秀，89.9 属于良好，60.0 属于及格。
 */
const char *score_grade_text(double score)
{
    if (score >= 90.0) {
        return "优秀";
    }
    if (score >= 80.0) {
        return "良好";
    }
    if (score >= 70.0) {
        return "中等";
    }
    if (score >= PASS_SCORE) {
        return "及格";
    }
    return "不及格";
}

Status stats_course(const Database *db, int course_id, CourseStats *out,
                    const char *term)
{
    size_t i;
    double sum = 0.0;
    int pass = 0;

    if (db == NULL || out == NULL) {
        return STATUS_ERR_INVALID;
    }
    memset(out, 0, sizeof *out);

    /* 指定了学期而该课不在这个学期：按"没有数据"处理，而不是悄悄算成全学期 */
    if (!term_matches(course_term_of(db, course_id), term)) {
        return STATUS_ERR_NOT_FOUND;
    }

    for (i = 0; i < db->scores.count; i++) {
        const Score *s = &db->scores.items[i];
        double       v;

        if (s->course_id != course_id) {
            continue;
        }
        /* FR-25：缓考、免修不占人数；缺考、违纪按 0 分计入 */
        if (!score_counts_in_stats(s)) {
            continue;
        }
        v = score_effective(s);
        if (out->count == 0) {
            out->highest = v;
            out->lowest = v;
        } else {
            if (v > out->highest) {
                out->highest = v;
            }
            if (v < out->lowest) {
                out->lowest = v;
            }
        }
        sum += v;
        out->count++;
        if (v >= PASS_SCORE) {
            pass++;
        }
        out->distribution[score_bucket(v)]++;
    }

    if (out->count == 0) {
        return STATUS_ERR_NOT_FOUND;
    }
    out->average = sum / (double)out->count;
    out->pass_rate = (double)pass / (double)out->count;
    return STATUS_OK;
}

Status stats_student_gpa(const Database *db, int student_id,
                         double *weighted_avg, double *gpa, const char *term)
{
    size_t i;
    size_t j;
    double score_sum = 0.0;
    double point_sum = 0.0;
    double credit_sum = 0.0;      /* 平均分的学分口径：含缺考/违纪 */
    double credit_gpa = 0.0;      /* GPA 的学分口径：只含正常成绩 */

    if (db == NULL || weighted_avg == NULL || gpa == NULL) {
        return STATUS_ERR_INVALID;
    }
    for (i = 0; i < db->scores.count; i++) {
        const Score *s = &db->scores.items[i];
        const Course *c = NULL;

        if (s->student_id != student_id) {
            continue;
        }
        for (j = 0; j < db->courses.count; j++) {
            if (db->courses.items[j].id == s->course_id) {
                c = &db->courses.items[j];
                break;
            }
        }
        if (c == NULL || c->credit <= 0.0) {
            continue;
        }
        /* FR-23：按成绩所属课程的学期过滤，不是按学生或班级 */
        if (!term_matches(c->term, term)) {
            continue;
        }
        /* FR-25：缓考、免修整体排除 */
        if (!score_counts_in_stats(s)) {
            continue;
        }
        score_sum += score_effective(s) * c->credit;
        credit_sum += c->credit;

        if (score_counts_in_gpa(s)) {
            point_sum += (double)score_gpa_point(s->final_score) * c->credit;
            credit_gpa += c->credit;
        }
    }

    if (credit_sum <= 0.0) {
        return STATUS_ERR_NOT_FOUND;
    }
    *weighted_avg = score_sum / credit_sum;
    /* 全是缺考/违纪时没有绩点可算，按 0 处理而不是除零 */
    *gpa = (credit_gpa > 0.0) ? (point_sum / credit_gpa / 10.0) : 0.0;
    return STATUS_OK;
}

static int cmp_rank(const void *a, const void *b)
{
    const StudentRank *x = (const StudentRank *)a;
    const StudentRank *y = (const StudentRank *)b;

    if (x->weighted_average > y->weighted_average) {
        return -1;
    }
    if (x->weighted_average < y->weighted_average) {
        return 1;
    }
    return 0;
}

/*
 * 班级整体统计（O-03 / BR-14）。
 *
 * 口径：先对班内每名学生算加权平均分（复用 stats_student_gpa），
 * 再对这批平均分求平均、最高、最低、及格率与五段分布。
 * 没有成绩的学生不计入。
 *
 * class_id 传 0 表示全部学生。
 * 全班都没有成绩时返回 STATUS_ERR_NOT_FOUND，不返回一堆 0 让界面画图。
 *
 * 及格率口径：加权平均分达到 PASS_SCORE 的学生数 / 有成绩的学生数。
 */
Status stats_class(const Database *db, int class_id, ClassStats *out,
                   const char *term)
{
    size_t i;
    double sum = 0.0;
    int pass = 0;

    if (db == NULL || out == NULL) {
        return STATUS_ERR_INVALID;
    }
    memset(out, 0, sizeof *out);

    for (i = 0; i < db->students.count; i++) {
        const Student *s = &db->students.items[i];
        double avg = 0.0;
        double gpa = 0.0;

        if (class_id > 0 && s->class_id != class_id) {
            continue;
        }
        /* 没有成绩的学生不参与统计 */
        if (stats_student_gpa(db, s->id, &avg, &gpa, term) != STATUS_OK) {
            continue;
        }

        if (out->count == 0) {
            out->highest = avg;
            out->lowest = avg;
        } else {
            if (avg > out->highest) {
                out->highest = avg;
            }
            if (avg < out->lowest) {
                out->lowest = avg;
            }
        }

        sum += avg;
        out->count++;
        if (avg >= PASS_SCORE) {
            pass++;
        }
        out->distribution[score_bucket(avg)]++;
    }

    if (out->count == 0) {
        return STATUS_ERR_NOT_FOUND;
    }

    out->average = sum / (double)out->count;
    out->pass_rate = (double)pass / (double)out->count;
    return STATUS_OK;
}

Status stats_class_rank(const Database *db, int class_id,
                        StudentRank *out, size_t cap, size_t *count,
                        const char *term)
{
    size_t i;
    size_t n = 0;

    if (db == NULL || out == NULL || count == NULL) {
        return STATUS_ERR_INVALID;
    }
    for (i = 0; i < db->students.count; i++) {
        const Student *s = &db->students.items[i];
        double avg = 0.0;
        double g = 0.0;

        if (class_id > 0 && s->class_id != class_id) {
            continue;
        }
        if (stats_student_gpa(db, s->id, &avg, &g, term) != STATUS_OK) {
            continue;   /* 没有成绩的学生不参与排名 */
        }
        if (n >= cap) {
            break;
        }
        out[n].student_id = s->id;
        out[n].weighted_average = avg;
        out[n].gpa = g;
        out[n].rank = 0;
        n++;
    }

    if (n == 0) {
        *count = 0;
        return STATUS_ERR_NOT_FOUND;
    }
    qsort(out, n, sizeof out[0], cmp_rank);

    /* 同分同名次，下一名按位置排 */
    for (i = 0; i < n; i++) {
        if (i > 0 && out[i].weighted_average == out[i - 1].weighted_average) {
            out[i].rank = out[i - 1].rank;
        } else {
            out[i].rank = (int)i + 1;
        }
    }
    *count = n;
    return STATUS_OK;
}

/*
 * 学业概览（FR-29）。
 * 口径与四张报表一致，只是换了个"按人汇总"的视角：
 *   挂科 —— 正常状态且总评 < 60
 *   已修 —— 正常状态且及格，学分累加
 *   排名 —— 复用 stats_class_rank，只取本人名次与班级人数
 */
Status stats_student_overview(const Database *db, int student_id,
                              const char *term, StudentOverview *out)
{
    const Student *s;
    size_t         i;
    size_t         j;
    int            counted = 0;
    double         score_sum = 0.0;
    double         credit_sum = 0.0;
    double         point_sum = 0.0;
    double         credit_gpa = 0.0;

    if (db == NULL || out == NULL) {
        return STATUS_ERR_INVALID;
    }
    memset(out, 0, sizeof *out);
    s = student_find((Database *)db, student_id);
    if (s == NULL) {
        return STATUS_ERR_NOT_FOUND;
    }

    for (i = 0; i < db->scores.count; i++) {
        const Score  *sc = &db->scores.items[i];
        const Course *c = NULL;

        if (sc->student_id != student_id) {
            continue;
        }
        for (j = 0; j < db->courses.count; j++) {
            if (db->courses.items[j].id == sc->course_id) {
                c = &db->courses.items[j];
                break;
            }
        }
        if (c == NULL || c->credit <= 0.0) {
            continue;
        }
        if (!term_matches(c->term, term)) {
            continue;
        }
        if (!score_counts_in_stats(sc)) {
            continue;                 /* 缓考、免修不占学分也不计入课程数 */
        }
        counted++;
        credit_sum += c->credit;
        score_sum += score_effective(sc) * c->credit;
        if (sc->status == SCORE_NORMAL) {
            if (sc->final_score < PASS_SCORE) {
                out->failed_count++;
            } else {
                out->credits_earned += c->credit;
            }
            point_sum += (double)score_gpa_point(sc->final_score) * c->credit;
            credit_gpa += c->credit;
        }
    }

    out->course_count = counted;
    out->credits_total = credit_sum;
    if (credit_sum > 0.0) {
        out->weighted_average = score_sum / credit_sum;
    }
    if (credit_gpa > 0.0) {
        out->gpa = point_sum / credit_gpa / 10.0;
    }

    /* 班内名次：没成绩就不给名次，避免显示"第 0 名" */
    if (counted > 0) {
        StudentRank *arr;
        size_t       cap = db->students.count;
        size_t       n = 0;

        if (cap > 0) {
            arr = (StudentRank *)calloc(cap, sizeof *arr);
            if (arr != NULL) {
                if (stats_class_rank(db, s->class_id, arr, cap, &n, term)
                    == STATUS_OK) {
                    size_t k;

                    out->class_size = (int)n;
                    for (k = 0; k < n; k++) {
                        if (arr[k].student_id == student_id) {
                            out->rank = arr[k].rank;
                            break;
                        }
                    }
                }
                free(arr);
            }
        }
    }
    return (counted > 0) ? STATUS_OK : STATUS_ERR_NOT_FOUND;
}
