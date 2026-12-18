#ifndef SCORE_COMMON_H
#define SCORE_COMMON_H

#include <stddef.h>

/* 程序基本信息 */
#define APP_NAME    "学生成绩管理系统"
#define APP_VERSION "0.1.0"

/* 字段长度（含结尾 '\0'） */
#define CODE_LEN  20
#define NAME_LEN  32
#define TEXT_LEN  64
#define TERM_LEN  16
#define HASH_LEN  17
#define SALT_LEN  17
#define PATH_LEN  260
#define LINE_LEN  1024

/* 成绩规则 */
#define SCORE_MIN      0.0
#define SCORE_MAX      100.0
#define USUAL_WEIGHT   0.3
#define EXAM_WEIGHT    0.7
#define PASS_SCORE     60.0

/* 统一错误码：负数表示失败，0 表示成功 */
typedef enum {
    STATUS_OK           = 0,
    STATUS_ERR_INVALID  = -1,   /* 参数或输入不合法 */
    STATUS_ERR_NOT_FOUND= -2,   /* 记录不存在 */
    STATUS_ERR_DUPLICATE= -3,   /* 唯一字段冲突 */
    STATUS_ERR_FULL     = -4,   /* 容量不足 */
    STATUS_ERR_IO       = -5,   /* 文件读写失败 */
    STATUS_ERR_AUTH     = -6,   /* 登录或口令错误 */
    STATUS_ERR_STATE    = -7,   /* 当前状态不允许该操作 */
    STATUS_ERR_MEMORY   = -8    /* 内存分配失败 */
} Status;

/* 错误码转中文提示，返回静态字符串，调用方不要 free */
const char *status_text(Status st);

#endif /* SCORE_COMMON_H */
