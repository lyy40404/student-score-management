#ifndef SCORE_UTILS_H
#define SCORE_UTILS_H

#include <stddef.h>
#include "common.h"
#include "types.h"

/* 内存：失败直接报错退出，避免到处判空 */
void *xmalloc(size_t size);
void *xcalloc(size_t count, size_t size);
void *xrealloc(void *ptr, size_t size);

/* 字符串：安全拷贝，超长截断并保证 '\0' */
void safe_strcpy(char *dst, size_t cap, const char *src);

/* 原地去掉首尾空白，返回同一指针 */
char *str_trim(char *s);

/* 空串或全空白返回 1 */
int is_blank(const char *s);

/* 解析整数/浮点，整串必须是数字，成功返回 1 */
int parse_int(const char *s, int *out);
int parse_double(const char *s, double *out);

/* 编码与格式校验 */
int valid_code(const char *s);    /* 学号、课程号：字母数字及 - _，长度 1..CODE_LEN-1 */
int valid_name(const char *s);    /* 姓名、班级名：非空，不含 '|' 和制表符 */

/* 当前时间，格式 YYYY-MM-DD HH:MM:SS */
void now_string(char *buf, size_t cap);

/* 枚举转中文 */
const char *category_text(int category);
const char *role_text(Role role);

#endif /* SCORE_UTILS_H */
