#ifndef SCORE_UI_H
#define SCORE_UI_H

#include <stddef.h>
#include "common.h"

/* 启动时调用一次：切换控制台到 UTF-8，避免中文乱码 */
void ui_init(void);

void ui_clear(void);
void ui_line(int width);
void ui_title(const char *title);
void ui_pause(void);

/* 读一行，去掉换行；返回 0 成功，-1 表示 EOF 或输入超长 */
int ui_read_line(const char *prompt, char *buf, size_t cap);

/* 读整数/浮点；直接回车返回 -1（视为取消），解析失败会提示重输 */
int ui_read_int(const char *prompt, int *out);
int ui_read_double(const char *prompt, double *out);

/* y/n 确认，返回 1 确认，0 取消 */
int ui_confirm(const char *prompt);

/* 打印菜单并读选择，返回 0..count；返回 -1 表示取消 */
int ui_menu(const char *title, const char *const *items, int count);

/* UTF-8 显示宽度：中日韩字符按 2 列计算，用于表格对齐 */
size_t ui_width(const char *s);

/* 打印字符串并按显示宽度补齐到 width 列 */
void ui_pad(const char *s, int width);

/* 按列宽打印一行单元格，宽度按显示列计算 */
void ui_row(const char *cells[], const int widths[], int n);

/* 打印与列宽匹配的分隔线 */
void ui_rule(const int widths[], int n);

/* 打印比例条，ratio 取 0~1 */
void ui_bar(double ratio, int width);

#endif /* SCORE_UI_H */
