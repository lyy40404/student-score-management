#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>
#include "utils.h"

void *xmalloc(size_t size)
{
    void *p = malloc(size == 0 ? 1 : size);
    if (p == NULL) {
        fprintf(stderr, "内存分配失败，程序退出。\n");
        exit(EXIT_FAILURE);
    }
    return p;
}

void *xcalloc(size_t count, size_t size)
{
    void *p = calloc(count == 0 ? 1 : count, size == 0 ? 1 : size);
    if (p == NULL) {
        fprintf(stderr, "内存分配失败，程序退出。\n");
        exit(EXIT_FAILURE);
    }
    return p;
}

void *xrealloc(void *ptr, size_t size)
{
    void *p = realloc(ptr, size == 0 ? 1 : size);
    if (p == NULL) {
        fprintf(stderr, "内存分配失败，程序退出。\n");
        exit(EXIT_FAILURE);
    }
    return p;
}

void safe_strcpy(char *dst, size_t cap, const char *src)
{
    if (dst == NULL || cap == 0) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    snprintf(dst, cap, "%s", src);
}

char *str_trim(char *s)
{
    char *end;

    if (s == NULL) {
        return NULL;
    }
    while (*s != '\0' && isspace((unsigned char)*s)) {
        s++;
    }
    end = s + strlen(s);
    while (end > s && isspace((unsigned char)*(end - 1))) {
        end--;
    }
    *end = '\0';
    return s;
}

int is_blank(const char *s)
{
    if (s == NULL) {
        return 1;
    }
    while (*s != '\0') {
        if (!isspace((unsigned char)*s)) {
            return 0;
        }
        s++;
    }
    return 1;
}

int parse_int(const char *s, int *out)
{
    char *end = NULL;
    long v;

    if (s == NULL || out == NULL || *s == '\0') {
        return 0;
    }
    v = strtol(s, &end, 10);
    if (end == s) {
        return 0;
    }
    while (*end != '\0' && isspace((unsigned char)*end)) {
        end++;
    }
    if (*end != '\0') {
        return 0;
    }
    *out = (int)v;
    return 1;
}

int parse_double(const char *s, double *out)
{
    char *end = NULL;
    double v;

    if (s == NULL || out == NULL || *s == '\0') {
        return 0;
    }
    v = strtod(s, &end);
    if (end == s) {
        return 0;
    }
    while (*end != '\0' && isspace((unsigned char)*end)) {
        end++;
    }
    if (*end != '\0') {
        return 0;
    }
    *out = v;
    return 1;
}

int valid_code(const char *s)
{
    size_t i;

    if (s == NULL || *s == '\0') {
        return 0;
    }
    if (strlen(s) >= CODE_LEN) {
        return 0;
    }
    for (i = 0; s[i] != '\0'; i++) {
        unsigned char c = (unsigned char)s[i];
        if (!isalnum(c) && c != '-' && c != '_') {
            return 0;
        }
    }
    return 1;
}

int valid_name(const char *s)
{
    if (s == NULL || is_blank(s)) {
        return 0;
    }
    if (strlen(s) >= NAME_LEN) {
        return 0;
    }
    if (strchr(s, '|') != NULL || strchr(s, '\t') != NULL) {
        return 0;
    }
    return 1;
}

void now_string(char *buf, size_t cap)
{
    time_t t;
    struct tm *lt;

    if (buf == NULL || cap == 0) {
        return;
    }
    t = time(NULL);
    lt = localtime(&t);
    if (lt == NULL) {
        buf[0] = '\0';
        return;
    }
    strftime(buf, cap, "%Y-%m-%d %H:%M:%S", lt);
}

const char *category_text(int category)
{
    switch (category) {
    case CATEGORY_REQUIRED: return "必修";
    case CATEGORY_ELECTIVE: return "选修";
    default:                return "未知";
    }
}

const char *role_text(Role role)
{
    switch (role) {
    case ROLE_ADMIN:   return "管理员";
    case ROLE_STUDENT: return "学生";
    case ROLE_TEACHER: return "教师";
    default:           return "未知";
    }
}
