#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "export.h"
#include "stats.h"
#include "student.h"
#include "course.h"
#include "class.h"
#include "score.h"
#include "utils.h"

/* 模块负责人：组员 C */

/* ---------------- 内部工具 ---------------- */

/* 学期过滤（FR-23）：term 为空视为"全部"，与加学期之前的行为一致 */
static int export_term_match(const char *course_term, const char *term)
{
    if (term == NULL || term[0] == '\0') {
        return 1;
    }
    return course_term != NULL && strcmp(course_term, term) == 0;
}

void export_name_with_term(const char *name, const char *term,
                           char *out, size_t cap)
{
    const char *dot;
    size_t      base_len;

    if (out == NULL || cap == 0) {
        return;
    }
    if (name == NULL) {
        out[0] = '\0';
        return;
    }
    /* 没传学期就原样返回：文件名与加学期之前完全一致，老链接不会失效 */
    if (term == NULL || term[0] == '\0') {
        snprintf(out, cap, "%s", name);
        return;
    }

    dot = strrchr(name, '.');
    base_len = (dot != NULL) ? (size_t)(dot - name) : strlen(name);
    if (dot != NULL) {
        snprintf(out, cap, "%.*s_%s%s", (int)base_len, name, term, dot);
    } else {
        snprintf(out, cap, "%s_%s", name, term);
    }
}

/*
 * HTML 转义：把 & < > " 换成实体，否则姓名里若含这些字符，
 * 浏览器会把它们当成标签解析，轻则显示错乱，重则破坏表格结构。
 * 课程数据里一般不会有，但导出是给人看的，稳妥起见做转义。
 */
static void html_escape(FILE *fp, const char *s)
{
    size_t i;

    if (s == NULL) {
        return;
    }
    for (i = 0; s[i] != '\0'; i++) {
        switch (s[i]) {
        case '&':  fputs("&amp;",  fp); break;
        case '<':  fputs("&lt;",   fp); break;
        case '>':  fputs("&gt;",   fp); break;
        case '"':  fputs("&quot;", fp); break;
        default:   fputc(s[i], fp);       break;
        }
    }
}

/* 写 HTML 头部。charset 必须声明，否则浏览器按 GBK 解码，中文全乱 */
static void html_head(FILE *fp, const char *title)
{
    fputs("<!DOCTYPE html>\n", fp);
    fputs("<html lang=\"zh-CN\">\n<head>\n", fp);
    fputs("<meta charset=\"utf-8\">\n", fp);
    fputs("<title>", fp);
    html_escape(fp, title);
    fputs("</title>\n", fp);
    fputs("<style>\n", fp);
    fputs("body{font-family:\"Microsoft YaHei\",sans-serif;margin:24px;}\n", fp);
    fputs("h1{font-size:20px;margin-bottom:4px;}\n", fp);
    fputs(".meta{color:#555;font-size:13px;margin-bottom:16px;}\n", fp);
    fputs("table{border-collapse:collapse;margin-bottom:16px;}\n", fp);
    fputs("th,td{border:1px solid #bbb;padding:6px 12px;font-size:14px;}\n", fp);
    fputs("th{background:#f0f0f0;text-align:left;}\n", fp);
    fputs("td.num{text-align:right;}\n", fp);
    fputs("@media print{.noprint{display:none}}\n", fp);
    fputs("</style>\n</head>\n<body>\n", fp);
    /* FR-30：导出的 HTML 也能直接打印，按钮本身不进打印结果 */
    fputs("<div class=\"noprint\" style=\"margin:8px 0\">"
          "<button onclick=\"window.print()\" style=\"padding:6px 14px;cursor:pointer\">"
          "打印本页</button></div>\n", fp);
}

static void html_tail(FILE *fp)
{
    fputs("</body>\n</html>\n", fp);
}

/*
 * 写 CSV 字段：把逗号和换行替换成空格。
 * 姓名里一般没有逗号，但若有，Excel 会把它拆成两列，
 * 导致列数与表头不一致（AC-60 专门查这个）。
 */
static void csv_field(FILE *fp, const char *s)
{
    size_t i;

    if (s == NULL) {
        return;
    }
    for (i = 0; s[i] != '\0'; i++) {
        char c = s[i];
        if (c == ',' || c == '\n' || c == '\r') {
            fputc(' ', fp);
        } else {
            fputc(c, fp);
        }
    }
}

/* 成绩按总评降序的比较函数，供 qsort 使用 */
static int cmp_score_desc(const void *a, const void *b)
{
    const Score *x = (const Score *)a;
    const Score *y = (const Score *)b;

    if (x->final_score > y->final_score) {
        return -1;
    }
    if (x->final_score < y->final_score) {
        return 1;
    }
    return 0;
}

/* ---------------- 学生成绩单 ---------------- */

Status export_student_report(const Database *db, int student_id, const char *path,
                            const char *term)
{
    FILE          *fp;
    const Student *stu;
    const Class   *cls;
    ScoreList      scores;
    size_t         i;
    size_t         shown = 0;
    double         weighted = 0.0;
    double         gpa = 0.0;
    Status         st;
    char           title[128];

    if (db == NULL || path == NULL) {
        return STATUS_ERR_INVALID;
    }

    stu = student_find((Database *)db, student_id);
    if (stu == NULL) {
        return STATUS_ERR_NOT_FOUND;
    }

    fp = fopen(path, "w");
    if (fp == NULL) {
        return STATUS_ERR_IO;
    }

    snprintf(title, sizeof title, "学生成绩单 - %s", stu->name);
    html_head(fp, title);

    fputs("<h1>学生成绩单</h1>\n<div class=\"meta\">\n", fp);
    fputs("学号：", fp);
    html_escape(fp, stu->student_no);
    fputs("　姓名：", fp);
    html_escape(fp, stu->name);
    fputs("　班级：", fp);
    cls = cls_find((Database *)db, stu->class_id);
    html_escape(fp, (cls != NULL) ? cls->name : "-");
    fputs("\n</div>\n", fp);

    score_list_init(&scores);
    st = score_list_student(db, student_id, &scores);
    if (st != STATUS_OK) {
        /* 没有成绩也要出一份成绩单，只是表格为空 */
        score_list_init(&scores);
    }

    fputs("<table>\n<tr><th>课程号</th><th>课程名</th><th>学分</th>"
          "<th>平时</th><th>期末</th><th>总评</th><th>等级</th></tr>\n", fp);

    for (i = 0; i < scores.count; i++) {
        const Score  *sc = &scores.items[i];
        const Course *c = course_find((Database *)db, sc->course_id);

        /* 传了学期就只列该学期的课，否则表格与下面按学期算的 GPA 对不上 */
        if (c != NULL && !export_term_match(c->term, term)) {
            continue;
        }
        shown++;

        fputs("<tr><td>", fp);
        html_escape(fp, (c != NULL) ? c->course_no : "-");
        fputs("</td><td>", fp);
        html_escape(fp, (c != NULL) ? c->name : "-");
        fputs("</td><td class=\"num\">", fp);
        fprintf(fp, "%.1f", (c != NULL) ? c->credit : 0.0);
        if (sc->status == SCORE_NORMAL) {
            fputs("</td><td class=\"num\">", fp);
            fprintf(fp, "%.1f", sc->usual);
            fputs("</td><td class=\"num\">", fp);
            fprintf(fp, "%.1f", sc->exam);
            fputs("</td><td class=\"num\">", fp);
            fprintf(fp, "%.1f", sc->final_score);
            fputs("</td><td>", fp);
            html_escape(fp, score_grade_text(sc->final_score));
        } else {
            /* FR-25：缺考/缓考/免修/违纪不写 0 分，直接写状态，否则会被当成考了 0 分 */
            fputs("</td><td class=\"num\">-</td><td class=\"num\">-</td>", fp);
            fputs("<td>", fp);
            html_escape(fp, score_status_text(sc->status));
            fputs("</td><td>-", fp);
        }
        fputs("</td></tr>\n", fp);
    }

    if (shown == 0) {
        fputs((term != NULL && term[0] != '\0')
              ? "<tr><td colspan=\"7\">该学期暂无成绩</td></tr>\n"
              : "<tr><td colspan=\"7\">暂无成绩</td></tr>\n", fp);
    }
    fputs("</table>\n", fp);

    if (stats_student_gpa(db, student_id, &weighted, &gpa, term) == STATUS_OK) {
        fputs("<div class=\"meta\">加权平均分：", fp);
        fprintf(fp, "%.2f", weighted);
        fputs("　GPA：", fp);
        fprintf(fp, "%.2f", gpa);
        fputs("</div>\n", fp);
    }

    html_tail(fp);
    score_list_free(&scores);

    if (fclose(fp) != 0) {
        return STATUS_ERR_IO;
    }
    return STATUS_OK;
}

/* ---------------- 课程成绩 CSV ---------------- */

Status export_course_csv(const Database *db, int course_id, const char *path,
                         const char *term)
{
    FILE          *fp;
    const Course  *course;
    ScoreList      scores;
    ScoreList      sorted;
    size_t         i;
    Status         st;

    if (db == NULL || path == NULL) {
        return STATUS_ERR_INVALID;
    }

    course = course_find((Database *)db, course_id);
    if (course == NULL) {
        return STATUS_ERR_NOT_FOUND;
    }
    /* 指定学期而该课不属于该学期：按"没有数据"处理 */
    if (!export_term_match(course->term, term)) {
        return STATUS_ERR_NOT_FOUND;
    }

    fp = fopen(path, "w");
    if (fp == NULL) {
        return STATUS_ERR_IO;
    }

    /* 首行写表头，AC-60 要求列数与表头一致 */
    fputs("学号,姓名,平时,期末,总评,等级\n", fp);

    score_list_init(&scores);
    score_list_init(&sorted);
    st = score_list_course(db, course_id, &scores);
    if (st == STATUS_OK) {
        /* 复制一份再排序，不改动 db 里的原始顺序 */
        for (i = 0; i < scores.count; i++) {
            if (score_list_push(&sorted, &scores.items[i]) != 0) {
                break;
            }
        }
        if (sorted.count > 1) {
            qsort(sorted.items, sorted.count, sizeof sorted.items[0],
                  cmp_score_desc);
        }
    }

    for (i = 0; i < sorted.count; i++) {
        const Score   *sc = &sorted.items[i];
        const Student *stu = student_find((Database *)db, sc->student_id);

        csv_field(fp, (stu != NULL) ? stu->student_no : "-");
        fputc(',', fp);
        csv_field(fp, (stu != NULL) ? stu->name : "-");
        if (sc->status == SCORE_NORMAL) {
            fprintf(fp, ",%.1f,%.1f,%.1f,", sc->usual, sc->exam, sc->final_score);
            csv_field(fp, score_grade_text(sc->final_score));
        } else {
            /* FR-25：CSV 里也写状态文字，避免被 Excel 当成 0 分统计 */
            fprintf(fp, ",-,-,");
            csv_field(fp, score_status_text(sc->status));
            fputc(',', fp);
            fputc('-', fp);
        }
        fputc('\n', fp);
    }

    score_list_free(&scores);
    score_list_free(&sorted);

    if (fclose(fp) != 0) {
        return STATUS_ERR_IO;
    }
    return STATUS_OK;
}

/* ---------------- 班级排名 HTML ---------------- */

Status export_class_rank_html(const Database *db, int class_id, const char *path,
                              const char *term)
{
    FILE        *fp;
    const Class *cls;
    StudentRank *ranks;
    size_t       count = 0;
    size_t       i;
    char         title[128];

    if (db == NULL || path == NULL) {
        return STATUS_ERR_INVALID;
    }

    cls = cls_find((Database *)db, class_id);
    if (cls == NULL) {
        return STATUS_ERR_NOT_FOUND;
    }

    /* 班级人数不会超过学生总数，按学生数分配足够安全 */
    if (db->students.count == 0) {
        return STATUS_ERR_NOT_FOUND;
    }
    ranks = calloc(db->students.count, sizeof *ranks);
    if (ranks == NULL) {
        return STATUS_ERR_MEMORY;
    }

    if (stats_class_rank(db, class_id, ranks, db->students.count, &count, term)
            != STATUS_OK) {
        free(ranks);
        return STATUS_ERR_NOT_FOUND;
    }

    fp = fopen(path, "w");
    if (fp == NULL) {
        free(ranks);
        return STATUS_ERR_IO;
    }

    snprintf(title, sizeof title, "班级排名 - %s", cls->name);
    html_head(fp, title);

    fputs("<h1>班级排名</h1>\n<div class=\"meta\">班级：", fp);
    html_escape(fp, cls->name);
    fputs("　专业：", fp);
    html_escape(fp, cls->major);
    fputs("　班主任：", fp);
    html_escape(fp, cls->advisor[0] != '\0' ? cls->advisor : "-");
    fputs("</div>\n", fp);

    fputs("<table>\n<tr><th>名次</th><th>学号</th><th>姓名</th>"
          "<th>加权平均分</th><th>GPA</th></tr>\n", fp);

    for (i = 0; i < count; i++) {
        const Student *stu = student_find((Database *)db, ranks[i].student_id);

        fputs("<tr><td class=\"num\">", fp);
        fprintf(fp, "%d", ranks[i].rank);
        fputs("</td><td>", fp);
        html_escape(fp, (stu != NULL) ? stu->student_no : "-");
        fputs("</td><td>", fp);
        html_escape(fp, (stu != NULL) ? stu->name : "-");
        fputs("</td><td class=\"num\">", fp);
        fprintf(fp, "%.2f", ranks[i].weighted_average);
        fputs("</td><td class=\"num\">", fp);
        fprintf(fp, "%.2f", ranks[i].gpa);
        fputs("</td></tr>\n", fp);
    }
    fputs("</table>\n", fp);

    fputs("<div class=\"meta\">共 ", fp);
    fprintf(fp, "%zu", count);
    fputs(" 人参与排名（无成绩的学生不计入）</div>\n", fp);

    html_tail(fp);
    free(ranks);

    if (fclose(fp) != 0) {
        return STATUS_ERR_IO;
    }
    return STATUS_OK;
}
