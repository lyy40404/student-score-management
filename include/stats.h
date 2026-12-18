#ifndef SCORE_STATS_H
#define SCORE_STATS_H

#include "storage.h"

/* 课程统计结果 */
typedef struct {
    int    count;          /* 有效成绩条数 */
    double average;        /* 平均分 */
    double highest;
    double lowest;
    double pass_rate;      /* 及格率，0~1 */
    int    distribution[5];/* <60, 60-69, 70-79, 80-89, 90-100 */
} CourseStats;

/* 班级排名中的一行 */
typedef struct {
    int    student_id;
    double weighted_average;  /* 按学分加权平均分 */
    double gpa;               /* 学分加权绩点 */
    int    rank;              /* 1 起 */
} StudentRank;

/* 班级整体统计：按每名学生自己的加权平均分再汇总 */
typedef struct {
    int    count;          /* 有成绩的学生数 */
    double average;        /* 加权平均分的平均 */
    double highest;
    double lowest;
    double pass_rate;
    int    distribution[5];
} ClassStats;

/* 百分制转绩点，采用常见的 10 档换算 */
int score_gpa_point(double score);

/* 总评转等级：优秀 / 良好 / 中等 / 及格 / 不及格 */
const char *score_grade_text(double score);

/*
 * 学期维度（FR-23）
 * -----------------
 * 四个统计函数的末位都带 term：
 *   term 为 NULL 或空串 → 全部学期（与加入该参数之前的行为完全一致）
 *   term 为 "2026-2027-1" 这类字符串 → 只统计 course.term 相同的课程
 * 过滤依据是成绩所属课程（Course.term），不是学生或班级。
 */

Status stats_course(const Database *db, int course_id, CourseStats *out,
                    const char *term);

/* 班级整体统计；class_id 传 0 表示全部 */
Status stats_class(const Database *db, int class_id, ClassStats *out,
                   const char *term);

/* 单名学生按学分加权的平均分与 GPA */
Status stats_student_gpa(const Database *db, int student_id,
                         double *weighted_avg, double *gpa, const char *term);

/* 学业概览（FR-29）：一门课一条，口径与统计一致（缓考/免修排除，缺考/违纪按 0 分不计绩点） */
typedef struct {
    int    course_count;      /* 参与统计的课程数（不含缓考/免修） */
    int    failed_count;      /* 挂科数：正常状态且总评 < 60 */
    double credits_earned;    /* 已修学分：正常且及格 */
    double credits_total;     /* 参与统计的总学分 */
    double weighted_average;
    double gpa;
    int    rank;              /* 班内名次，1 起；没有成绩时 0 */
    int    class_size;        /* 参与排名的班级人数 */
} StudentOverview;

Status stats_student_overview(const Database *db, int student_id,
                              const char *term, StudentOverview *out);

/* 班级排名：out 容量 cap，写入条数放在 count；按加权平均分降序 */
Status stats_class_rank(const Database *db, int class_id,
                        StudentRank *out, size_t cap, size_t *count,
                        const char *term);

#endif /* SCORE_STATS_H */
