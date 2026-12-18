#ifndef SCORE_EXPORT_H
#define SCORE_EXPORT_H

#include "storage.h"

/*
 * 报表导出（FR-15 / O-05）
 * ------------------------
 * 三个导出函数都把结果写到调用方给的 path，不负责拼路径。
 * 文件名规则见 BR-15，由调用方用 db_data_path() 拼好后传入：
 *   report_<学号>.html   学生成绩单
 *   course_<课程号>.csv  课程成绩
 *   class_<班级编号>.html 班级排名
 *
 * 统一用 ASCII 文件名，避开中文文件名在 Windows 上的编码问题。
 *
 * HTML 一律写 <meta charset="utf-8">，否则浏览器按 GBK 解码，中文全乱。
 * CSV 首行写表头，字段里的逗号会被替换成空格，保证列数与表头一致。
 */

/* 学生成绩单导出 HTML：学号、姓名、班级、各课程成绩与加权平均分、GPA */
Status export_student_report(const Database *db, int student_id, const char *path,
                            const char *term);

/* 课程成绩导出 CSV：按总评降序，列为 学号,姓名,平时,期末,总评,等级 */
Status export_course_csv(const Database *db, int course_id, const char *path,
                         const char *term);

/* 班级排名导出 HTML：按加权平均分降序，同分同名次 */
Status export_class_rank_html(const Database *db, int class_id, const char *path,
                              const char *term);

/*
 * 导出文件名里的学期后缀（FR-23 口径 3）。
 * term 为空时原样返回 name（文件名不变，保证不加学期时行为与以前一致）；
 * term 非空时插在扩展名前：report_2026001.html → report_2026001_2026-2027-1.html
 * 调用方要保证 out 至少有 PATH_LEN 字节。
 */
void export_name_with_term(const char *name, const char *term,
                           char *out, size_t cap);

#endif /* SCORE_EXPORT_H */
