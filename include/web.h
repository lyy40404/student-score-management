#ifndef SCORE_WEB_H
#define SCORE_WEB_H

#include <stddef.h>

#include "common.h"
#include "storage.h"

/*
 * Web 界面层（O-10 / docs/05-Web界面实现规格说明.md）
 * ---------------------------------------------------
 * 与 menu.c 平级：都是「界面层」，只调服务层函数，不碰 db->*.items 数组。
 * 本层不包含 ui.h，不调用任何 ui_* 函数（那是控制台专用）。
 *
 * 只监听 127.0.0.1，进程内直接调用服务层，业务逻辑仍只有 C 这一份。
 */

/* 启动 HTTP 服务并进入请求循环；正常停止返回 0，端口占用等失败返回非 0 */
int web_run(Database *db, int port);

/* ---------- 以下为纯函数，供 tests/test_all.c 直接断言 ---------- */

/* JSON 字符串转义：处理 " \ 与控制字符，UTF-8 字节原样保留 */
void web_json_escape(const char *src, char *dst, size_t cap);

/* Status 转 HTTP 状态码（§4.3 映射表） */
int web_status_http(Status st);

/* Status 转错误码字符串，如 STATUS_ERR_DUPLICATE -> "DUPLICATE" */
const char *web_status_code(Status st);

/* URL 解码（%XX 与 '+'），成功返回 1；出现非法转义返回 0 */
int web_url_decode(const char *src, char *dst, size_t cap);

/* 文件名是否安全：拒绝 .. / \ : 与空名，用于防路径穿越 */
int web_path_safe(const char *name);

#endif /* SCORE_WEB_H */
