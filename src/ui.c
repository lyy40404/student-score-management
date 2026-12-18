#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#ifdef _WIN32
#include <windows.h>
#endif

#include "ui.h"
#include "utils.h"

/*
 * 中文控制台的两个坑，这里一次性处理掉：
 * 1. 源码是 UTF-8，Windows 控制台默认 GBK，必须把输出代码页切到 65001；
 * 2. printf 的 %-20s 按字节补齐，一个汉字占 3 字节但显示 2 列，表格会歪，
 *    所以所有定宽输出都走 ui_pad，按显示宽度补齐。
 */

void ui_init(void)
{
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif
}

void ui_clear(void)
{
#ifdef _WIN32
    system("cls");
#else
    printf("\033[2J\033[H");
#endif
}

void ui_line(int width)
{
    int i;
    for (i = 0; i < width; i++) {
        putchar('-');
    }
    putchar('\n');
}

void ui_title(const char *title)
{
    ui_line(48);
    printf("  %s\n", (title == NULL) ? "" : title);
    ui_line(48);
}

void ui_pause(void)
{
    char buf[8];
    printf("\n  按回车继续...");
    fflush(stdout);
    if (fgets(buf, sizeof buf, stdin) == NULL) {
        /* EOF 时什么也做不了，交给上层继续判断 */
    }
}

int ui_read_line(const char *prompt, char *buf, size_t cap)
{
    size_t n;

    if (buf == NULL || cap == 0) {
        return -1;
    }
    if (prompt != NULL) {
        printf("%s", prompt);
    }
    fflush(stdout);
    if (fgets(buf, (int)cap, stdin) == NULL) {
        buf[0] = '\0';
        return -1;
    }
    n = strlen(buf);
    if (n > 0 && buf[n - 1] == '\n') {
        buf[--n] = '\0';
        if (n > 0 && buf[n - 1] == '\r') {
            buf[--n] = '\0';
        }
    } else {
        int ch;
        while ((ch = getchar()) != '\n' && ch != EOF) {
            /* 丢弃超长部分 */
        }
    }
    return 0;
}

int ui_read_int(const char *prompt, int *out)
{
    char buf[64];

    for (;;) {
        if (ui_read_line(prompt, buf, sizeof buf) != 0) {
            return -1;
        }
        if (buf[0] == '\0') {
            return -1;
        }
        if (parse_int(buf, out)) {
            return 0;
        }
        printf("  请输入整数。\n");
    }
}

int ui_read_double(const char *prompt, double *out)
{
    char buf[64];

    for (;;) {
        if (ui_read_line(prompt, buf, sizeof buf) != 0) {
            return -1;
        }
        if (buf[0] == '\0') {
            return -1;
        }
        if (parse_double(buf, out)) {
            return 0;
        }
        printf("  请输入数字。\n");
    }
}

int ui_confirm(const char *prompt)
{
    char buf[16];

    if (ui_read_line(prompt, buf, sizeof buf) != 0) {
        return 0;
    }
    return (buf[0] == 'y' || buf[0] == 'Y');
}

int ui_menu(const char *title, const char *const *items, int count)
{
    int choice;
    int i;

    ui_title(title);
    for (i = 0; i < count; i++) {
        printf("  %d. %s\n", i + 1, items[i]);
    }
    printf("  0. 返回\n");
    ui_line(48);
    if (ui_read_int("  请选择: ", &choice) != 0) {
        return -1;
    }
    if (choice < 0 || choice > count) {
        printf("  没有这个选项。\n");
        ui_pause();
        return -1;
    }
    return choice;
}

size_t ui_width(const char *s)
{
    size_t w = 0;
    const unsigned char *p;

    if (s == NULL) {
        return 0;
    }
    p = (const unsigned char *)s;
    while (*p != '\0') {
        if (*p < 0x80) {
            w += 1;
            p += 1;
        } else if ((*p & 0xE0) == 0xC0) {
            w += 1;
            p += 2;
        } else if ((*p & 0xF0) == 0xE0) {
            w += 2;          /* 汉字、全角标点 */
            p += 3;
        } else if ((*p & 0xF8) == 0xF0) {
            w += 2;
            p += 4;
        } else {
            w += 1;
            p += 1;
        }
    }
    return w;
}

void ui_pad(const char *s, int width)
{
    size_t w = ui_width(s);

    printf("%s", (s == NULL) ? "" : s);
    while ((int)w < width) {
        putchar(' ');
        w++;
    }
}

void ui_row(const char *cells[], const int widths[], int n)
{
    int i;

    for (i = 0; i < n; i++) {
        ui_pad(cells[i], widths[i]);
        if (i + 1 < n) {
            putchar(' ');
        }
    }
    putchar('\n');
}

void ui_rule(const int widths[], int n)
{
    int i;
    int j;

    for (i = 0; i < n; i++) {
        for (j = 0; j < widths[i]; j++) {
            putchar('-');
        }
        if (i + 1 < n) {
            putchar(' ');
        }
    }
    putchar('\n');
}

void ui_bar(double ratio, int width)
{
    int i;
    int filled;

    if (width <= 0) {
        return;
    }
    if (ratio < 0.0) {
        ratio = 0.0;
    }
    if (ratio > 1.0) {
        ratio = 1.0;
    }
    filled = (int)(ratio * (double)width + 0.5);
    for (i = 0; i < width; i++) {
        putchar((i < filled) ? '#' : '-');
    }
}
