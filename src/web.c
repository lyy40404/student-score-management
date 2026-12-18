/*
 * web.c —— Web 图形界面层（HTTP 服务 + JSON 接口）
 *
 * 分层说明
 * --------
 * 本文件属于「界面层」，与 menu.c 平级：
 *   浏览器  ──HTTP/JSON──>  本文件  ──直接调用──>  服务层（student.c 等）
 *
 * 因此这里只调用服务层函数，不直接读写 db->students.items 数组，
 * 也不包含 ui.h、不调用任何 ui_* 函数。新增 Web 层不需要改动服务层一行代码。
 *
 * 只监听 127.0.0.1：课程项目单机使用，监听 0.0.0.0 会把成绩数据暴露到局域网。
 * 不引第三方库：HTTP 只用 Winsock / POSIX socket，JSON 收发自己实现。
 */

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <winsock2.h>
#  include <ws2tcpip.h>
typedef SOCKET web_sock_t;
#  define WEB_INVALID_SOCK INVALID_SOCKET
#  define web_closesock    closesocket
#else
#  include <arpa/inet.h>
#  include <netinet/in.h>
#  include <sys/socket.h>
#  include <unistd.h>
typedef int web_sock_t;
#  define WEB_INVALID_SOCK (-1)
#  define web_closesock    close
#endif

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "auth.h"
#include "class.h"
#include "common.h"
#include "course.h"
#include "export.h"
#include "score.h"
#include "stats.h"
#include "storage.h"
#include "student.h"
#include "utils.h"
#include "web.h"

/* 导入模块内的通用工具，备份恢复（FR-26）与学生批量操作（FR-28）也要用 */
static int restore_from_bak(Database *db);
static int copy_file(const char *src, const char *dst);

/* 数组/对象取值在文件后段实现，前面的接口也要用，这里先声明 */
static const char *json_value_ptr(const char *json, const char *key);
static int json_array_next(const char **cur, char *buf, size_t cap);

#define WEB_PORT_DEFAULT 8080
#define WEB_HEAD_MAX     65536
#define WEB_BODY_MAX     (8 * 1024 * 1024)   /* 批量导入时单次请求可达数 MB */
#define WEB_PAGE_SIZE    15
#define WEB_SESSION_MAX  64
#define WEB_SESSION_TTL  (8 * 60 * 60)   /* 8 小时 */
#define WEB_LOG_LINES    20
#define WEB_LOG_WIDTH    512

/* 排序比较函数（定义在文件末尾，此处前置声明供上层调用） */
static int cmp_student_no(const void *a, const void *b);
static int cmp_student_name(const void *a, const void *b);
static int cmp_student_class(const void *a, const void *b);
static int cmp_class_name(const void *a, const void *b);
static int cmp_course_no(const void *a, const void *b);
static int cmp_course_name(const void *a, const void *b);
static int cmp_course_credit(const void *a, const void *b);
static int cmp_score_final_desc(const void *a, const void *b);
static int cmp_score_course_no(const void *a, const void *b);

/* ============================================================
 * 一、动态字符串缓冲
 * ============================================================ */

typedef struct {
    char  *p;
    size_t len;
    size_t cap;
} Buf;

static void buf_init(Buf *b)
{
    b->p = NULL;
    b->len = 0;
    b->cap = 0;
}

static void buf_reserve(Buf *b, size_t extra)
{
    size_t need;
    size_t cap;
    char  *np;

    need = b->len + extra + 1;
    if (need <= b->cap) {
        return;
    }
    cap = (b->cap > 0) ? b->cap : 256;
    while (cap < need) {
        cap *= 2;
    }
    np = (char *)xrealloc(b->p, cap);
    b->p = np;
    b->cap = cap;
}

static void buf_add(Buf *b, const char *s, size_t n)
{
    if (n == 0) {
        return;
    }
    buf_reserve(b, n);
    memcpy(b->p + b->len, s, n);
    b->len += n;
    b->p[b->len] = '\0';
}

static void buf_adds(Buf *b, const char *s)
{
    if (s != NULL) {
        buf_add(b, s, strlen(s));
    }
}

static void buf_addc(Buf *b, char c)
{
    buf_reserve(b, 1);
    b->p[b->len++] = c;
    b->p[b->len] = '\0';
}

static void buf_addf(Buf *b, const char *fmt, ...)
{
    va_list ap;
    int     n;

    va_start(ap, fmt);
    n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n < 0) {
        return;
    }
    buf_reserve(b, (size_t)n);
    va_start(ap, fmt);
    vsnprintf(b->p + b->len, (size_t)n + 1, fmt, ap);
    va_end(ap);
    b->len += (size_t)n;
}

static void buf_free(Buf *b)
{
    free(b->p);
    b->p = NULL;
    b->len = 0;
    b->cap = 0;
}

/* ============================================================
 * 二、JSON 输出
 * ============================================================ */

/*
 * 转义规则：只转 JSON 必须转的字符（" \ 和控制字符），
 * 中文等 UTF-8 多字节字符原样保留——转成 \uXXXX 会把文件撑大且没必要。
 */
void web_json_escape(const char *src, char *dst, size_t cap)
{
    size_t o = 0;

    if (dst == NULL || cap == 0) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    while (*src != '\0' && o + 7 < cap) {
        unsigned char c = (unsigned char)*src;

        switch (c) {
        case '"':  dst[o++] = '\\'; dst[o++] = '"';  break;
        case '\\': dst[o++] = '\\'; dst[o++] = '\\'; break;
        case '\b': dst[o++] = '\\'; dst[o++] = 'b';  break;
        case '\f': dst[o++] = '\\'; dst[o++] = 'f';  break;
        case '\n': dst[o++] = '\\'; dst[o++] = 'n';  break;
        case '\r': dst[o++] = '\\'; dst[o++] = 'r';  break;
        case '\t': dst[o++] = '\\'; dst[o++] = 't';  break;
        default:
            if (c < 0x20) {
                o += (size_t)snprintf(dst + o, cap - o, "\\u%04x", (unsigned)c);
            } else {
                dst[o++] = (char)c;
            }
            break;
        }
        src++;
    }
    dst[o] = '\0';
}

/* 把字符串按 JSON 字符串字面量写入缓冲（含两侧引号） */
static void buf_json_str(Buf *b, const char *s)
{
    char tmp[512];

    web_json_escape(s, tmp, sizeof tmp);
    buf_addc(b, '"');
    buf_adds(b, tmp);
    buf_addc(b, '"');
}

/* ============================================================
 * 三、JSON 解析（够用的最小实现）
 * ============================================================ */

static const char *json_ws(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') {
        p++;
    }
    return p;
}

static const char *json_skip_string(const char *p)
{
    p++;                                  /* 跳过起始引号 */
    while (*p != '\0') {
        if (*p == '\\' && p[1] != '\0') {
            p += 2;
            continue;
        }
        if (*p == '"') {
            return p + 1;
        }
        p++;
    }
    return NULL;
}

static const char *json_skip_value(const char *p)
{
    p = json_ws(p);
    if (*p == '"') {
        return json_skip_string(p);
    }
    if (*p == '{' || *p == '[') {
        int depth = 0;

        while (*p != '\0') {
            if (*p == '"') {
                p = json_skip_string(p);
                if (p == NULL) {
                    return NULL;
                }
                continue;
            }
            if (*p == '{' || *p == '[') {
                depth++;
            } else if (*p == '}' || *p == ']') {
                depth--;
                if (depth == 0) {
                    return p + 1;
                }
            }
            p++;
        }
        return NULL;
    }
    while (*p != '\0' && *p != ',' && *p != '}' && *p != ']') {
        p++;
    }
    return p;
}

/*
 * 在顶层对象里查 key，把值的原始文本（未反转义）写到 raw。
 * 只解析一层：请求体都是扁平对象，够用且不易出错。
 * 返回 1 找到，0 没找到或格式不对。
 */
static int json_lookup(const char *json, const char *key, char *raw, size_t cap)
{
    const char *p;

    if (json == NULL || key == NULL || raw == NULL || cap == 0) {
        return 0;
    }
    p = json_ws(json);
    if (*p != '{') {
        return 0;
    }
    p++;
    for (;;) {
        const char *ks;
        const char *ke;
        size_t      klen;

        p = json_ws(p);
        if (*p != '"') {
            return 0;
        }
        ks = p + 1;
        p = json_skip_string(p);
        if (p == NULL) {
            return 0;
        }
        ke = p - 1;
        klen = (size_t)(ke - ks);

        p = json_ws(p);
        if (*p != ':') {
            return 0;
        }
        p = json_ws(p + 1);

        if (klen == strlen(key) && strncmp(ks, key, klen) == 0) {
            const char *ve = json_skip_value(p);
            size_t      n;

            if (ve == NULL) {
                return 0;
            }
            n = (size_t)(ve - p);
            while (n > 0 && (p[n - 1] == ' ' || p[n - 1] == '\t' ||
                             p[n - 1] == '\n' || p[n - 1] == '\r')) {
                n--;
            }
            if (n >= cap) {
                n = cap - 1;
            }
            memcpy(raw, p, n);
            raw[n] = '\0';
            return 1;
        }

        p = json_skip_value(p);
        if (p == NULL) {
            return 0;
        }
        p = json_ws(p);
        if (*p == ',') {
            p++;
            continue;
        }
        return 0;
    }
}

/* 把 \uXXXX 的码点写成 UTF-8 */
static size_t json_put_utf8(unsigned cp, char *out)
{
    if (cp < 0x80u) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800u) {
        out[0] = (char)(0xC0u | (cp >> 6));
        out[1] = (char)(0x80u | (cp & 0x3Fu));
        return 2;
    }
    out[0] = (char)(0xE0u | (cp >> 12));
    out[1] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
    out[2] = (char)(0x80u | (cp & 0x3Fu));
    return 3;
}

static int json_hex4(const char *p, unsigned *out)
{
    unsigned v = 0;
    int      i;

    for (i = 0; i < 4; i++) {
        char c = p[i];

        v <<= 4;
        if (c >= '0' && c <= '9') {
            v |= (unsigned)(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            v |= (unsigned)(c - 'a' + 10);
        } else if (c >= 'A' && c <= 'F') {
            v |= (unsigned)(c - 'A' + 10);
        } else {
            return 0;
        }
    }
    *out = v;
    return 1;
}

/* raw 必须是带引号的 JSON 字符串字面量；反转义后写入 out */
static int json_unescape(const char *raw, char *out, size_t cap)
{
    const char *p;
    size_t      o = 0;

    if (raw == NULL || raw[0] != '"') {
        return 0;
    }
    p = raw + 1;
    while (*p != '\0' && *p != '"') {
        unsigned cp;
        size_t   need;

        if (o + 4 >= cap) {
            break;
        }
        if (*p != '\\') {
            out[o++] = *p++;
            continue;
        }
        p++;
        switch (*p) {
        case '"':  out[o++] = '"';  p++; break;
        case '\\': out[o++] = '\\'; p++; break;
        case '/':  out[o++] = '/';  p++; break;
        case 'b':  out[o++] = '\b'; p++; break;
        case 'f':  out[o++] = '\f'; p++; break;
        case 'n':  out[o++] = '\n'; p++; break;
        case 'r':  out[o++] = '\r'; p++; break;
        case 't':  out[o++] = '\t'; p++; break;
        case 'u':
            if (!json_hex4(p + 1, &cp)) {
                return 0;
            }
            need = json_put_utf8(cp, out + o);
            o += need;
            p += 5;
            break;
        default:
            return 0;
        }
    }
    out[o] = '\0';
    return 1;
}

static int json_string(const char *json, const char *key, char *out, size_t cap)
{
    char raw[1024];

    if (!json_lookup(json, key, raw, sizeof raw)) {
        return 0;
    }
    return json_unescape(raw, out, cap);
}

static int json_int(const char *json, const char *key, int *out)
{
    char raw[64];

    if (!json_lookup(json, key, raw, sizeof raw)) {
        return 0;
    }
    if (raw[0] == '"') {
        return 0;
    }
    return parse_int(raw, out);
}

static int json_double(const char *json, const char *key, double *out)
{
    char raw[64];

    if (!json_lookup(json, key, raw, sizeof raw)) {
        return 0;
    }
    if (raw[0] == '"') {
        return 0;
    }
    return parse_double(raw, out);
}

/* ============================================================
 * 四、Status 与 HTTP 的映射（§4.3）
 * ============================================================ */

int web_status_http(Status st)
{
    switch (st) {
    case STATUS_OK:            return 200;
    case STATUS_ERR_INVALID:   return 400;
    case STATUS_ERR_NOT_FOUND: return 404;
    case STATUS_ERR_DUPLICATE: return 409;
    case STATUS_ERR_FULL:      return 507;
    case STATUS_ERR_IO:        return 500;
    case STATUS_ERR_AUTH:      return 401;
    case STATUS_ERR_STATE:     return 409;
    case STATUS_ERR_MEMORY:    return 500;
    default:                   return 500;
    }
}

const char *web_status_code(Status st)
{
    switch (st) {
    case STATUS_OK:            return "OK";
    case STATUS_ERR_INVALID:   return "INVALID";
    case STATUS_ERR_NOT_FOUND: return "NOT_FOUND";
    case STATUS_ERR_DUPLICATE: return "DUPLICATE";
    case STATUS_ERR_FULL:      return "FULL";
    case STATUS_ERR_IO:        return "IO";
    case STATUS_ERR_AUTH:      return "AUTH";
    case STATUS_ERR_STATE:     return "STATE";
    case STATUS_ERR_MEMORY:    return "MEMORY";
    default:                   return "UNKNOWN";
    }
}

/* ============================================================
 * 五、URL 解码与路径安全
 * ============================================================ */

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

int web_url_decode(const char *src, char *dst, size_t cap)
{
    size_t o = 0;

    if (src == NULL || dst == NULL || cap == 0) {
        return 0;
    }
    while (*src != '\0') {
        if (o + 1 >= cap) {
            break;
        }
        if (*src == '%') {
            int hi = hex_val(src[1]);
            int lo = (hi < 0) ? -1 : hex_val(src[2]);

            if (hi < 0 || lo < 0) {
                return 0;
            }
            dst[o++] = (char)((hi << 4) | lo);
            src += 3;
            continue;
        }
        if (*src == '+') {
            dst[o++] = ' ';
            src++;
            continue;
        }
        dst[o++] = *src++;
    }
    dst[o] = '\0';
    return 1;
}

int web_path_safe(const char *name)
{
    if (name == NULL || name[0] == '\0') {
        return 0;
    }
    if (strstr(name, "..") != NULL) {
        return 0;
    }
    if (strchr(name, '/') != NULL || strchr(name, '\\') != NULL) {
        return 0;
    }
    if (strchr(name, ':') != NULL) {
        return 0;
    }
    return 1;
}

/* ============================================================
 * 六、会话表（内存）
 * ============================================================ */

typedef struct {
    int         used;             /* 空槽为 0 */
    int         user_id;
    Role        role;
    int         ref_id;
    char        username[CODE_LEN];
    time_t      expire;
    char        token[33];
} Session;

static Session g_sessions[WEB_SESSION_MAX];

static void make_token(char out[33])
{
    static unsigned seq = 0;
    char s1[SALT_LEN];
    char s2[SALT_LEN];
    char tmp[64];

    auth_make_salt(s1);
    auth_make_salt(s2);
    seq++;
    /* 两个随机盐 + 时间戳 + 序号，拼满 32 个十六进制字符 */
    snprintf(tmp, sizeof tmp, "%s%s%08x%08x", s1, s2,
             (unsigned)time(NULL), (unsigned)seq);
    safe_strcpy(out, 33, tmp);
}

static Session *session_create(const User *u)
{
    Session *ss = NULL;
    time_t   now = time(NULL);
    int      i;

    for (i = 0; i < WEB_SESSION_MAX; i++) {
        if (g_sessions[i].used && g_sessions[i].expire <= now) {
            g_sessions[i].used = 0;
        }
        if (!g_sessions[i].used) {
            ss = &g_sessions[i];
            break;
        }
    }
    if (ss == NULL) {
        return NULL;                      /* 会话表满：视为登录失败，不覆盖有效会话 */
    }
    memset(ss, 0, sizeof *ss);
    ss->used = 1;
    ss->user_id = u->id;
    ss->role = u->role;
    ss->ref_id = u->ref_id;
    safe_strcpy(ss->username, sizeof ss->username, u->username);
    ss->expire = now + WEB_SESSION_TTL;
    make_token(ss->token);
    return ss;
}

static Session *session_find(const char *token)
{
    time_t now = time(NULL);
    int    i;

    if (token == NULL || token[0] == '\0') {
        return NULL;
    }
    for (i = 0; i < WEB_SESSION_MAX; i++) {
        if (!g_sessions[i].used) {
            continue;
        }
        if (g_sessions[i].expire <= now) {
            g_sessions[i].used = 0;
            continue;
        }
        if (strcmp(g_sessions[i].token, token) == 0) {
            return &g_sessions[i];
        }
    }
    return NULL;
}

static void session_drop(const char *token)
{
    int i;

    for (i = 0; i < WEB_SESSION_MAX; i++) {
        if (g_sessions[i].used && strcmp(g_sessions[i].token, token) == 0) {
            g_sessions[i].used = 0;
        }
    }
}

/* 删除某用户的全部会话（改口令后旧会话失效） */
static void session_drop_user(int user_id)
{
    int i;

    for (i = 0; i < WEB_SESSION_MAX; i++) {
        if (g_sessions[i].used && g_sessions[i].user_id == user_id) {
            g_sessions[i].used = 0;
        }
    }
}

/* ============================================================
 * 七、HTTP 请求解析
 * ============================================================ */

typedef struct {
    char   method[8];
    char   path[1024];
    char   query[1024];
    char   token[80];
    char  *body;
    size_t body_len;
} Request;

static int ieq_n(const char *a, const char *b, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        if (a[i] == '\0' || b[i] == '\0') {
            return 0;
        }
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) {
            return 0;
        }
    }
    return 1;
}

/* 在头部块里取某个头的值；name 用小写 */
static int header_get(const char *head, const char *name, char *out, size_t cap)
{
    const char *p = head;
    size_t      nlen = strlen(name);

    while (*p != '\0') {
        const char *eol = strchr(p, '\n');
        const char *end = (eol != NULL) ? eol : (p + strlen(p));
        const char *colon;

        if (p == head) {                   /* 跳过请求行 */
            p = (eol != NULL) ? eol + 1 : end;
            continue;
        }
        colon = memchr(p, ':', (size_t)(end - p));
        if (colon != NULL && (size_t)(colon - p) == nlen &&
            ieq_n(p, name, nlen)) {
            const char *v = colon + 1;
            size_t      len;

            while (v < end && (*v == ' ' || *v == '\t')) {
                v++;
            }
            len = (size_t)(end - v);
            while (len > 0 && (v[len - 1] == '\r' || v[len - 1] == ' ' ||
                               v[len - 1] == '\t')) {
                len--;
            }
            if (len >= cap) {
                len = cap - 1;
            }
            memcpy(out, v, len);
            out[len] = '\0';
            return 1;
        }
        p = (eol != NULL) ? eol + 1 : end;
    }
    return 0;
}

/*
 * 读一个请求。返回 1 成功，0 连接已断或请求不合法。
 * 只支持 Content-Length 定长请求体——本项目前端只发这种，不需要 chunked。
 */
static int http_read_request(web_sock_t c, Request *rq)
{
    char  *head;
    size_t used = 0;
    char  *sep;
    size_t hdr_end;
    size_t sep_len;
    size_t content_len = 0;
    char   tmp[64];

    memset(rq, 0, sizeof *rq);
    head = (char *)xmalloc(WEB_HEAD_MAX + 1);

    for (;;) {
        int n;

        if (used >= WEB_HEAD_MAX) {
            free(head);
            return 0;
        }
        n = recv(c, head + used, (int)(WEB_HEAD_MAX - used), 0);
        if (n <= 0) {
            free(head);
            return 0;
        }
        used += (size_t)n;
        head[used] = '\0';
        sep = strstr(head, "\r\n\r\n");
        if (sep != NULL) {
            break;
        }
        sep = strstr(head, "\n\n");       /* 容忍只有 \n 的客户端 */
        if (sep != NULL) {
            break;
        }
    }

    /* 先记下分隔符长度再截断，否则 sep[0] 被写成 0 后就判断不出来了 */
    sep_len = (sep[0] == '\r') ? 4u : 2u;
    hdr_end = (size_t)(sep - head) + sep_len;
    /* 在分隔符处截断，而不是在 body 起点：那里是请求体的第一个字节 */
    sep[0] = '\0';

    /* 请求行：METHOD SP PATH SP VERSION */
    {
        char *sp1 = strchr(head, ' ');
        char *sp2;
        size_t mlen;
        size_t plen;

        if (sp1 == NULL) {
            free(head);
            return 0;
        }
        mlen = (size_t)(sp1 - head);
        if (mlen == 0 || mlen >= sizeof rq->method) {
            free(head);
            return 0;
        }
        memcpy(rq->method, head, mlen);
        rq->method[mlen] = '\0';

        sp2 = strchr(sp1 + 1, ' ');
        if (sp2 == NULL) {
            sp2 = sp1 + 1 + strlen(sp1 + 1);
        }
        plen = (size_t)(sp2 - (sp1 + 1));
        if (plen >= sizeof rq->path) {
            plen = sizeof rq->path - 1;
        }
        memcpy(rq->path, sp1 + 1, plen);
        rq->path[plen] = '\0';
    }

    /* 拆查询串 */
    {
        char *q = strchr(rq->path, '?');

        if (q != NULL) {
            size_t qlen;

            *q = '\0';
            qlen = strlen(q + 1);
            if (qlen >= sizeof rq->query) {
                qlen = sizeof rq->query - 1;
            }
            memcpy(rq->query, q + 1, qlen);
            rq->query[qlen] = '\0';
        }
    }

    /* 路径解码（%E4%B8%AD 之类） */
    {
        char decoded[1024];

        if (web_url_decode(rq->path, decoded, sizeof decoded)) {
            safe_strcpy(rq->path, sizeof rq->path, decoded);
        }
    }

    /* token */
    if (header_get(head, "authorization", tmp, sizeof tmp)) {
        const char *v = tmp;

        if (ieq_n(v, "bearer ", 7)) {
            v += 7;
        }
        safe_strcpy(rq->token, sizeof rq->token, v);
    }

    /* 请求体 */
    if (header_get(head, "content-length", tmp, sizeof tmp)) {
        int v = 0;

        if (parse_int(tmp, &v) && v > 0) {
            content_len = (size_t)v;
        }
    }
    if (content_len > WEB_BODY_MAX) {
        free(head);
        return 0;
    }
    rq->body = (char *)xmalloc(content_len + 1);
    rq->body_len = content_len;
    rq->body[0] = '\0';

    if (content_len > 0) {
        /*
         * head[hdr_end] 被写成 '\0' 只影响字符串视图，不影响其后字节，
         * 所以已到达的请求体字节数 = 收到的总字节 - 头部长度。
         * 请求体起点用 sep + 分隔符长度，不能按字符串长度推算。
         */
        size_t have = used - hdr_end;

        if (have > content_len) {
            have = content_len;
        }
        if (have > 0) {
            memcpy(rq->body, sep + sep_len, have);
        }
        while (have < content_len) {
            int n = recv(c, rq->body + have, (int)(content_len - have), 0);

            if (n <= 0) {
                free(head);
                free(rq->body);
                rq->body = NULL;
                return 0;
            }
            have += (size_t)n;
        }
        rq->body[content_len] = '\0';
    }

    free(head);
    return 1;
}

/* ============================================================
 * 八、HTTP 响应
 * ============================================================ */

static void send_all(web_sock_t c, const char *data, size_t len)
{
    size_t sent = 0;

    while (sent < len) {
        int n = send(c, data + sent, (int)(len - sent), 0);

        if (n <= 0) {
            return;
        }
        sent += (size_t)n;
    }
}

static const char *http_reason(int status)
{
    switch (status) {
    case 200: return "OK";
    case 204: return "No Content";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 409: return "Conflict";
    case 413: return "Payload Too Large";
    case 500: return "Internal Server Error";
    case 507: return "Insufficient Storage";
    default:  return "Error";
    }
}

static void send_response(web_sock_t c, int status, const char *ctype,
                          const char *body, size_t blen)
{
    char  head[512];
    int   n;

    n = snprintf(head, sizeof head,
                 "HTTP/1.1 %d %s\r\n"
                 "Content-Type: %s\r\n"
                 "Content-Length: %lu\r\n"
                 "Cache-Control: no-store\r\n"
                 "Connection: close\r\n"
                 "\r\n",
                 status, http_reason(status), ctype,
                 (unsigned long)blen);
    if (n > 0) {
        send_all(c, head, (size_t)n);
    }
    if (blen > 0 && body != NULL) {
        send_all(c, body, blen);
    }
}

#define WEB_CT_JSON  "application/json; charset=utf-8"
#define WEB_CT_HTML  "text/html; charset=utf-8"
#define WEB_CT_CSS   "text/css; charset=utf-8"
#define WEB_CT_JS    "application/javascript; charset=utf-8"
#define WEB_CT_TEXT  "text/plain; charset=utf-8"
#define WEB_CT_CSV   "text/csv; charset=utf-8"

static void send_json_raw(web_sock_t c, int status, const char *json)
{
    send_response(c, status, WEB_CT_JSON, json, strlen(json));
}

static void send_ok_raw(web_sock_t c, const char *data_json)
{
    Buf b;

    buf_init(&b);
    buf_adds(&b, "{\"ok\":true,\"data\":");
    buf_adds(&b, (data_json != NULL) ? data_json : "null");
    buf_adds(&b, "}");
    send_json_raw(c, 200, b.p);
    buf_free(&b);
}

static void send_error(web_sock_t c, int status, const char *code, const char *msg)
{
    Buf b;

    buf_init(&b);
    buf_adds(&b, "{\"ok\":false,\"error\":{\"code\":");
    buf_json_str(&b, code);
    buf_adds(&b, ",\"message\":");
    buf_json_str(&b, (msg != NULL) ? msg : "操作失败");
    buf_adds(&b, "}}");
    send_json_raw(c, status, b.p);
    buf_free(&b);
}

/* 用 Status 发错误；msg 为 NULL 时用 status_text 的默认文案 */
static void send_status_error(web_sock_t c, Status st, const char *msg)
{
    int status = web_status_http(st);

    if (status == 200) {
        status = 500;
    }
    send_error(c, status, web_status_code(st),
               (msg != NULL) ? msg : status_text(st));
}

/* 带格式化的错误响应，用于把具体值写进提示（U-2） */
static void send_errorf(web_sock_t c, int status, const char *code,
                        const char *fmt, ...)
{
    Buf     msg;
    va_list ap;
    int     n;

    buf_init(&msg);
    va_start(ap, fmt);
    n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n > 0) {
        buf_reserve(&msg, (size_t)n);
        va_start(ap, fmt);
        vsnprintf(msg.p, (size_t)n + 1, fmt, ap);
        va_end(ap);
        msg.len = (size_t)n;
    }
    send_error(c, status, code, (msg.p != NULL) ? msg.p : "操作失败");
    buf_free(&msg);
}

/* ============================================================
 * 九、静态文件
 * ============================================================ */

static int read_file(const char *path, Buf *out)
{
    FILE *fp;
    char  chunk[4096];
    size_t n;

    fp = fopen(path, "rb");
    if (fp == NULL) {
        return 0;
    }
    while ((n = fread(chunk, 1, sizeof chunk, fp)) > 0) {
        buf_add(out, chunk, n);
    }
    fclose(fp);
    return 1;
}

static const char *ctype_of(const char *name)
{
    size_t n = strlen(name);

    if (n >= 5 && ieq_n(name + n - 5, ".html", 5)) {
        return WEB_CT_HTML;
    }
    if (n >= 3 && ieq_n(name + n - 3, ".js", 3)) {
        return WEB_CT_JS;
    }
    if (n >= 4 && ieq_n(name + n - 4, ".css", 4)) {
        return WEB_CT_CSS;
    }
    if (n >= 4 && ieq_n(name + n - 4, ".csv", 4)) {
        return WEB_CT_CSV;
    }
    if (n >= 4 && ieq_n(name + n - 4, ".txt", 4)) {
        return WEB_CT_TEXT;
    }
    return "application/octet-stream";
}

/* 从 web/ 目录取静态资源；只认这三类扩展名，避免把源码暴露出去 */
static void serve_web_file(web_sock_t c, const char *path)
{
    char full[PATH_LEN];
    Buf  content;
    const char *name = path + 1;
    size_t n;

    if (path[0] != '/' || path[1] == '\0') {
        send_errorf(c, 404, "NOT_FOUND", "页面不存在");
        return;
    }
    if (!web_path_safe(name)) {
        send_errorf(c, 403, "FORBIDDEN", "非法路径");
        return;
    }
    n = strlen(name);
    if (!((n >= 5 && ieq_n(name + n - 5, ".html", 5)) ||
          (n >= 3 && ieq_n(name + n - 3, ".js", 3)) ||
          (n >= 4 && ieq_n(name + n - 4, ".css", 4)) ||
          (n >= 4 && ieq_n(name + n - 4, ".ico", 4)))) {
        send_errorf(c, 404, "NOT_FOUND", "页面不存在");
        return;
    }

    snprintf(full, sizeof full, "web/%s", name);
    buf_init(&content);
    if (!read_file(full, &content)) {
        buf_free(&content);
        send_errorf(c, 404, "NOT_FOUND", "页面不存在");
        return;
    }
    send_response(c, 200, ctype_of(name), content.p, content.len);
    buf_free(&content);
}

/* /exports/<文件名>：让浏览器能直接打开导出的报表 */
static void serve_export(Database *db, web_sock_t c, const char *path)
{
    const char *name = path + 9;
    char        full[PATH_LEN];
    Buf         content;

    if (!web_path_safe(name)) {
        send_errorf(c, 403, "FORBIDDEN", "非法路径：导出文件名不允许包含目录");
        return;
    }
    if (strstr(name, ".html") == NULL && strstr(name, ".csv") == NULL &&
        strstr(name, ".txt") == NULL) {
        send_errorf(c, 403, "FORBIDDEN", "只允许访问导出的报表文件");
        return;
    }
    db_data_path(db, name, full, sizeof full);
    buf_init(&content);
    if (!read_file(full, &content)) {
        buf_free(&content);
        send_errorf(c, 404, "NOT_FOUND", "报表文件不存在，请先导出");
        return;
    }
    send_response(c, 200, ctype_of(name), content.p, content.len);
    buf_free(&content);
}

/* ============================================================
 * 十、查询参数
 * ============================================================ */

static int qparam(const char *query, const char *key, char *out, size_t cap)
{
    const char *p = query;
    size_t      klen = strlen(key);

    while (p != NULL && *p != '\0') {
        const char *amp = strchr(p, '&');
        const char *end = (amp != NULL) ? amp : (p + strlen(p));
        const char *eq = memchr(p, '=', (size_t)(end - p));

        if (eq != NULL && (size_t)(eq - p) == klen && strncmp(p, key, klen) == 0) {
            char raw[512];
            size_t len = (size_t)(end - eq - 1);

            if (len >= sizeof raw) {
                len = sizeof raw - 1;
            }
            memcpy(raw, eq + 1, len);
            raw[len] = '\0';
            return web_url_decode(raw, out, cap);
        }
        p = (amp != NULL) ? amp + 1 : NULL;
    }
    return 0;
}

static int qparam_int(const char *query, const char *key, int *out)
{
    char tmp[64];

    if (!qparam(query, key, tmp, sizeof tmp)) {
        return 0;
    }
    return parse_int(tmp, out);
}

/* 每页条数：默认 15（规格 §3.3），下拉框等场景允许显式放大，上限 500 */
static int page_size_of(const char *query)
{
    int n = 0;

    if (qparam_int(query, "page_size", &n) && n > 0) {
        if (n > 500) {
            n = 500;
        }
        return n;
    }
    return WEB_PAGE_SIZE;
}

/* 分页窗口：把请求的页码夹到合法范围 */
static void page_window(size_t total, int req_page, int page_size,
                        size_t *start, size_t *end, int *page)
{
    int pages = (int)((total + (size_t)page_size - 1) / (size_t)page_size);

    if (pages < 1) {
        pages = 1;
    }
    if (req_page < 1) {
        req_page = 1;
    }
    if (req_page > pages) {
        req_page = pages;
    }
    *start = (size_t)(req_page - 1) * (size_t)page_size;
    *end = *start + (size_t)page_size;
    if (*end > total) {
        *end = total;
    }
    *page = req_page;
}

/* ============================================================
 * 十一、实体序列化
 * ============================================================ */

static void json_student(Buf *b, Database *db, const Student *s)
{
    Class *cls = cls_find(db, s->class_id);

    buf_adds(b, "{\"id\":");
    buf_addf(b, "%d", s->id);
    buf_adds(b, ",\"student_no\":");
    buf_json_str(b, s->student_no);
    buf_adds(b, ",\"name\":");
    buf_json_str(b, s->name);
    buf_adds(b, ",\"gender\":");
    buf_json_str(b, s->gender);
    buf_addf(b, ",\"class_id\":%d,\"class_name\":", s->class_id);
    buf_json_str(b, (cls != NULL) ? cls->name : "");
    buf_addf(b, ",\"enroll_year\":%d,\"phone\":", s->enroll_year);
    buf_json_str(b, s->phone);
    buf_adds(b, ",\"email\":");
    buf_json_str(b, s->email);
    buf_addf(b, ",\"active\":%d}", s->active);
}

static void json_class(Buf *b, const Class *c, int student_count)
{
    buf_adds(b, "{\"id\":");
    buf_addf(b, "%d", c->id);
    buf_adds(b, ",\"name\":");
    buf_json_str(b, c->name);
    buf_adds(b, ",\"major\":");
    buf_json_str(b, c->major);
    buf_addf(b, ",\"grade_year\":%d,\"advisor\":", c->grade_year);
    buf_json_str(b, c->advisor);
    buf_addf(b, ",\"student_count\":%d}", student_count);
}

static void json_user(Buf *b, Database *db, const User *u)
{
    const Student *s = (u->ref_id > 0) ? student_find(db, u->ref_id) : NULL;

    buf_adds(b, "{\"id\":");
    buf_addf(b, "%d", u->id);
    buf_adds(b, ",\"username\":");
    buf_json_str(b, u->username);
    buf_addf(b, ",\"role\":%d,\"ref_id\":%d,\"active\":%d",
             (int)u->role, u->ref_id, u->active);
    buf_adds(b, ",\"student_name\":");
    buf_json_str(b, (s != NULL) ? s->name : "");
    buf_adds(b, ",\"class_name\":");
    if (s != NULL) {
        Class *cls = cls_find(db, s->class_id);

        buf_json_str(b, (cls != NULL) ? cls->name : "");
    } else {
        buf_json_str(b, "");
    }
    buf_addc(b, '}');
}

static void json_course(Buf *b, const Course *c)
{
    buf_adds(b, "{\"id\":");
    buf_addf(b, "%d", c->id);
    buf_adds(b, ",\"course_no\":");
    buf_json_str(b, c->course_no);
    buf_adds(b, ",\"name\":");
    buf_json_str(b, c->name);
    buf_addf(b, ",\"credit\":%.1f,\"hours\":%d,\"term\":", c->credit, c->hours);
    buf_json_str(b, c->term);
    buf_adds(b, ",\"teacher\":");
    buf_json_str(b, c->teacher);
    buf_addf(b, ",\"category\":%d,\"category_text\":", c->category);
    buf_json_str(b, category_text(c->category));
    buf_addc(b, '}');
}

static void json_score(Buf *b, Database *db, const Score *s)
{
    Student *stu = student_find(db, s->student_id);
    Course  *co = course_find(db, s->course_id);

    buf_adds(b, "{\"id\":");
    buf_addf(b, "%d", s->id);
    buf_addf(b, ",\"student_id\":%d,\"student_no\":", s->student_id);
    buf_json_str(b, (stu != NULL) ? stu->student_no : "");
    buf_adds(b, ",\"student_name\":");
    buf_json_str(b, (stu != NULL) ? stu->name : "");
    buf_addf(b, ",\"course_id\":%d,\"course_no\":", s->course_id);
    buf_json_str(b, (co != NULL) ? co->course_no : "");
    buf_adds(b, ",\"course_name\":");
    buf_json_str(b, (co != NULL) ? co->name : "");
    buf_addf(b, ",\"credit\":%.1f", (co != NULL) ? co->credit : 0.0);
    buf_addf(b, ",\"usual\":%.1f,\"exam\":%.1f,\"final_score\":%.1f",
             s->usual, s->exam, s->final_score);
    buf_addf(b, ",\"status\":%d", s->status);
    buf_adds(b, ",\"status_text\":");
    buf_json_str(b, score_status_text(s->status));
    /* 非正常状态没有等级可言，grade 直接给状态文字，前端只认一个字段 */
    buf_adds(b, ",\"grade\":");
    buf_json_str(b, (s->status == SCORE_NORMAL)
                     ? score_grade_text(s->final_score)
                     : score_status_text(s->status));
    buf_adds(b, ",\"updated_at\":");
    buf_json_str(b, s->updated_at);
    buf_adds(b, ",\"updated_by\":");
    buf_json_str(b, s->updated_by);
    buf_addc(b, '}');
}

/* ============================================================
 * 十二、入参装配与逐字段校验
 *
 * 服务层的 *_validate 只返回一个笼统的 STATUS_ERR_INVALID，
 * 界面层必须自己再判一次，才能给出「学号不合法」这种具体原因（U-2）。
 * ============================================================ */

static void err_set(Buf *err, const char *fmt, ...)
{
    va_list ap;
    int     n;

    if (err->len > 0) {
        return;                            /* 只保留第一个错误 */
    }
    va_start(ap, fmt);
    n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n < 0) {
        return;
    }
    buf_reserve(err, (size_t)n);
    va_start(ap, fmt);
    vsnprintf(err->p + err->len, (size_t)n + 1, fmt, ap);
    va_end(ap);
    err->len += (size_t)n;
}

static int field_string(const char *body, const char *key, char *out,
                        size_t cap, int *present)
{
    char tmp[512];

    *present = json_string(body, key, tmp, sizeof tmp);
    if (*present) {
        safe_strcpy(out, cap, tmp);
    }
    return *present;
}

/* 学生：新增时 base 全为空，修改时 base 是原记录 */
static int fill_student(Database *db, const char *body, Student *s, Buf *err)
{
    int present = 0;
    char tmp[256];

    if (field_string(body, "student_no", s->student_no,
                     sizeof s->student_no, &present) || s->student_no[0] == '\0') {
        if (is_blank(s->student_no)) {
            err_set(err, "学号不能为空");
            return 0;
        }
        if (!valid_code(s->student_no)) {
            err_set(err, "学号「%s」不合法：只能包含字母、数字、- 和 _，长度 1–19",
                    s->student_no);
            return 0;
        }
    }

    if (field_string(body, "name", s->name, sizeof s->name, &present) ||
        s->name[0] == '\0') {
        if (is_blank(s->name)) {
            err_set(err, "姓名不能为空");
            return 0;
        }
        if (!valid_name(s->name)) {
            err_set(err, "姓名「%s」不合法：不能包含竖线或制表符", s->name);
            return 0;
        }
    }

    if (field_string(body, "gender", s->gender, sizeof s->gender, &present) ||
        s->gender[0] == '\0') {
        if (strcmp(s->gender, "男") != 0 && strcmp(s->gender, "女") != 0) {
            err_set(err, "性别只能填「男」或「女」，当前值：%s",
                    s->gender[0] ? s->gender : "（空）");
            return 0;
        }
    }

    if (json_int(body, "class_id", &s->class_id)) {
        if (s->class_id <= 0) {
            err_set(err, "请选择所属班级");
            return 0;
        }
        if (cls_find(db, s->class_id) == NULL) {
            err_set(err, "班级不存在（编号 %d），请先创建班级", s->class_id);
            return 0;
        }
    } else if (cls_find(db, s->class_id) == NULL) {
        err_set(err, "请选择所属班级");
        return 0;
    }

    if (json_int(body, "enroll_year", &s->enroll_year)) {
        if (s->enroll_year < 2000 || s->enroll_year > 2100) {
            err_set(err, "入学年份需在 2000 到 2100 之间，当前值：%d",
                    s->enroll_year);
            return 0;
        }
    }

    if (field_string(body, "phone", tmp, sizeof tmp, &present)) {
        safe_strcpy(s->phone, sizeof s->phone, tmp);
    }
    if (field_string(body, "email", tmp, sizeof tmp, &present)) {
        safe_strcpy(s->email, sizeof s->email, tmp);
    }
    if (json_int(body, "active", &s->active)) {
        if (s->active != 0 && s->active != 1) {
            err_set(err, "状态只能是 0（离校）或 1（在读）");
            return 0;
        }
    }
    return 1;
}

static int fill_class(const char *body, Class *c, Buf *err)
{
    int  present = 0;
    char tmp[256];

    if (field_string(body, "name", c->name, sizeof c->name, &present) ||
        c->name[0] == '\0') {
        if (is_blank(c->name)) {
            err_set(err, "班级名不能为空");
            return 0;
        }
        if (!valid_name(c->name)) {
            err_set(err, "班级名「%s」不合法：不能包含竖线或制表符", c->name);
            return 0;
        }
    }
    if (field_string(body, "major", tmp, sizeof tmp, &present)) {
        safe_strcpy(c->major, sizeof c->major, tmp);
    }
    if (field_string(body, "advisor", tmp, sizeof tmp, &present)) {
        safe_strcpy(c->advisor, sizeof c->advisor, tmp);
    }
    if (json_int(body, "grade_year", &c->grade_year)) {
        if (c->grade_year < 2000 || c->grade_year > 2100) {
            err_set(err, "入学年份需在 2000 到 2100 之间，当前值：%d",
                    c->grade_year);
            return 0;
        }
    }
    return 1;
}

static int fill_course(const char *body, Course *c, Buf *err)
{
    int  present = 0;
    char tmp[256];

    if (field_string(body, "course_no", c->course_no,
                     sizeof c->course_no, &present) || c->course_no[0] == '\0') {
        if (is_blank(c->course_no)) {
            err_set(err, "课程号不能为空");
            return 0;
        }
        if (!valid_code(c->course_no)) {
            err_set(err, "课程号「%s」不合法：只能包含字母、数字、- 和 _，长度 1–19",
                    c->course_no);
            return 0;
        }
    }
    if (field_string(body, "name", c->name, sizeof c->name, &present) ||
        c->name[0] == '\0') {
        if (is_blank(c->name)) {
            err_set(err, "课程名不能为空");
            return 0;
        }
        if (!valid_name(c->name)) {
            err_set(err, "课程名「%s」不合法：不能包含竖线或制表符", c->name);
            return 0;
        }
    }
    if (json_double(body, "credit", &c->credit)) {
        if (c->credit < 0.5 || c->credit > 20.0) {
            err_set(err, "学分需在 0.5 到 20 之间，当前值：%.1f", c->credit);
            return 0;
        }
    }
    if (json_int(body, "hours", &c->hours)) {
        if (c->hours < 0 || c->hours > 300) {
            err_set(err, "学时需在 0 到 300 之间，当前值：%d", c->hours);
            return 0;
        }
    }
    if (field_string(body, "term", c->term, sizeof c->term, &present) ||
        c->term[0] == '\0') {
        /* 学期格式由服务层再校验一次，这里先给可读提示 */
        size_t tl = strlen(c->term);

        if (tl != 11 || c->term[4] != '-' || c->term[9] != '-') {
            err_set(err, "学期格式应为 YYYY-YYYY-N，例如 2026-2027-1，当前值：%s",
                    c->term[0] ? c->term : "（空）");
            return 0;
        }
    }
    if (field_string(body, "teacher", tmp, sizeof tmp, &present)) {
        safe_strcpy(c->teacher, sizeof c->teacher, tmp);
    }
    if (json_int(body, "category", &c->category)) {
        if (c->category != CATEGORY_REQUIRED && c->category != CATEGORY_ELECTIVE) {
            err_set(err, "课程类别只能是 1（必修）或 2（选修）");
            return 0;
        }
    }
    return 1;
}

/* ============================================================
 * 十三、接口实现
 * ============================================================ */

static void deny_if_student(web_sock_t c, const Session *ss)
{
    if (ss->role != ROLE_ADMIN) {
        send_errorf(c, 403, "FORBIDDEN", "当前账号无权执行该操作，请使用管理员账号");
    }
}

static int is_student_role(const Session *ss)
{
    return ss->role != ROLE_ADMIN;
}

/* ---------- 认证 ---------- */

static void h_login(Database *db, web_sock_t c, const Request *rq)
{
    char         username[CODE_LEN];
    char         password[64];
    const User  *user = NULL;
    Session     *ss;
    Status       st;
    Buf          b;

    if (!json_string(rq->body, "username", username, sizeof username)) {
        send_errorf(c, 400, "INVALID", "请输入用户名");
        return;
    }
    if (!json_string(rq->body, "password", password, sizeof password)) {
        send_errorf(c, 400, "INVALID", "请输入口令");
        return;
    }

    st = auth_login(db, username, password, &user);
    if (st != STATUS_OK) {
        /*
         * FR-21：停用和口令错在 auth_login 里都归成 STATUS_ERR_AUTH，
         * 但界面上要能区分——否则管理员停了号，本人只会以为是自己输错了。
         * 只在失败路径上多扫一次账号表，正常登录不受影响。
         */
        UserList all;
        int      inactive = 0;

        user_list_init(&all);
        if (auth_user_list(db, username, &all) == STATUS_OK) {
            size_t i;

            for (i = 0; i < all.count; i++) {
                if (strcmp(all.items[i].username, username) == 0 &&
                    all.items[i].active == 0) {
                    inactive = 1;
                    break;
                }
            }
        }
        user_list_free(&all);

        audit_log(db, username, "LOGIN_FAIL", inactive ? "账号已停用" : "登录失败");
        if (inactive) {
            send_errorf(c, 401, "AUTH", "账号已停用，请联系管理员");
        } else {
            send_errorf(c, 401, "AUTH", "用户名或口令错误");
        }
        return;
    }

    ss = session_create(user);
    if (ss == NULL) {
        send_errorf(c, 500, "MEMORY", "在线会话已满，请稍后重试或重启程序");
        return;
    }
    audit_log(db, user->username, "LOGIN", "登录成功");

    buf_init(&b);
    buf_adds(&b, "{\"token\":");
    buf_json_str(&b, ss->token);
    buf_addf(&b, ",\"user\":{\"id\":%d,\"username\":", user->id);
    buf_json_str(&b, user->username);
    buf_addf(&b, ",\"role\":%d,\"ref_id\":%d}", (int)user->role, user->ref_id);
    buf_addc(&b, '}');
    send_ok_raw(c, b.p);
    buf_free(&b);
}

static void h_logout(web_sock_t c, const Request *rq)
{
    session_drop(rq->token);
    send_ok_raw(c, "null");
}

static void h_change_password(Database *db, web_sock_t c,
                              const Request *rq, Session *ss)
{
    char   old_pwd[64];
    char   new_pwd[64];
    char   confirm[64];
    Status st;

    if (!json_string(rq->body, "old_password", old_pwd, sizeof old_pwd)) {
        send_errorf(c, 400, "INVALID", "请输入当前口令");
        return;
    }
    if (!json_string(rq->body, "new_password", new_pwd, sizeof new_pwd)) {
        send_errorf(c, 400, "INVALID", "请输入新口令");
        return;
    }
    if (!json_string(rq->body, "confirm", confirm, sizeof confirm)) {
        send_errorf(c, 400, "INVALID", "请再次输入新口令");
        return;
    }
    if (strlen(new_pwd) < 6) {
        send_errorf(c, 400, "INVALID", "新口令至少 6 位，当前长度 %lu 位",
                   (unsigned long)strlen(new_pwd));
        return;
    }
    if (strcmp(new_pwd, confirm) != 0) {
        send_errorf(c, 400, "INVALID", "两次输入的新口令不一致");
        return;
    }

    st = auth_change_password(db, ss->user_id, old_pwd, new_pwd);
    if (st != STATUS_OK) {
        if (st == STATUS_ERR_AUTH) {
            send_errorf(c, 401, "AUTH", "当前口令不正确");
        } else {
            send_status_error(c, st, "口令修改失败：新口令至少 6 位");
        }
        return;
    }
    audit_log(db, ss->username, "CHANGE_PASSWORD", "修改口令成功");
    if (db_save(db) != STATUS_OK) {
        send_errorf(c, 500, "IO", "口令已改但保存失败，请检查 data/ 目录权限");
        return;
    }
    session_drop_user(ss->user_id);        /* 改完口令强制重新登录 */
    send_ok_raw(c, "null");
}

/* ---------- 学生 ---------- */

static void h_students_list(Database *db, web_sock_t c, const Request *rq,
                            const Session *ss)
{
    char        keyword[128];
    int         class_id = 0;
    int         page = 1;
    int         page_size = WEB_PAGE_SIZE;
    char        sort[16];
    StudentList list;
    size_t      start;
    size_t      end;
    size_t      i;
    Buf         b;

    if (ss->role != ROLE_ADMIN) {
        deny_if_student(c, ss);
        return;
    }
    memset(keyword, 0, sizeof keyword);
    qparam(rq->query, "keyword", keyword, sizeof keyword);
    qparam_int(rq->query, "class_id", &class_id);
    qparam_int(rq->query, "page", &page);
    memset(sort, 0, sizeof sort);
    if (!qparam(rq->query, "sort", sort, sizeof sort)) {
        safe_strcpy(sort, sizeof sort, "no");
    }

    student_list_init(&list);
    if (student_list(db, keyword, class_id, &list) != STATUS_OK) {
        student_list_free(&list);
        send_errorf(c, 500, "MEMORY", "读取学生列表失败：内存不足");
        return;
    }

    if (strcmp(sort, "name") == 0) {
        qsort(list.items, list.count, sizeof list.items[0], cmp_student_name);
    } else if (strcmp(sort, "class") == 0) {
        qsort(list.items, list.count, sizeof list.items[0], cmp_student_class);
    } else {
        qsort(list.items, list.count, sizeof list.items[0], cmp_student_no);
    }

    page_size = page_size_of(rq->query);
    page_window(list.count, page, page_size, &start, &end, &page);

    buf_init(&b);
    buf_adds(&b, "{\"items\":[");
    for (i = start; i < end; i++) {
        if (i > start) {
            buf_addc(&b, ',');
        }
        json_student(&b, db, &list.items[i]);
    }
    buf_adds(&b, "],\"total\":");
    buf_addf(&b, "%lu", (unsigned long)list.count);
    buf_addf(&b, ",\"page\":%d,\"page_size\":%d}", page, page_size);
    send_ok_raw(c, b.p);
    buf_free(&b);
    student_list_free(&list);
}

/* GET /api/teacher/students：仅列出本人任教课程已有成绩的学生 */
static void h_teacher_students(Database *db, web_sock_t c, const Request *rq,
                               const Session *ss)
{
    char keyword[128];
    int class_id = 0;
    int page = 1;
    int page_size;
    StudentList list;
    size_t i, j, start, end;
    Buf b;

    if (ss->role != ROLE_TEACHER) {
        send_errorf(c, 403, "FORBIDDEN", "仅教师账号可查看任教课程学生");
        return;
    }
    memset(keyword, 0, sizeof keyword);
    qparam(rq->query, "keyword", keyword, sizeof keyword);
    qparam_int(rq->query, "class_id", &class_id);
    qparam_int(rq->query, "page", &page);
    student_list_init(&list);
    for (i = 0; i < db->scores.count; i++) {
        const Score *sc = &db->scores.items[i];
        Course *co = course_find(db, sc->course_id);
        Student *stu;
        int duplicate = 0;
        if (co == NULL || strcmp(co->teacher, ss->username) != 0) continue;
        stu = student_find(db, sc->student_id);
        if (stu == NULL || (class_id > 0 && stu->class_id != class_id)) continue;
        if (keyword[0] != '\0' && strstr(stu->student_no, keyword) == NULL &&
            strstr(stu->name, keyword) == NULL) continue;
        for (j = 0; j < list.count; j++) {
            if (list.items[j].id == stu->id) { duplicate = 1; break; }
        }
        if (!duplicate && student_list_push(&list, stu) != 0) {
            student_list_free(&list);
            send_errorf(c, 500, "MEMORY", "读取任教课程学生失败：内存不足");
            return;
        }
    }
    if (list.count > 1) qsort(list.items, list.count, sizeof list.items[0], cmp_student_no);
    page_size = page_size_of(rq->query);
    page_window(list.count, page, page_size, &start, &end, &page);
    buf_init(&b);
    buf_adds(&b, "{\"items\":[");
    for (i = start; i < end; i++) {
        if (i > start) buf_addc(&b, ',');
        json_student(&b, db, &list.items[i]);
    }
    buf_adds(&b, "],\"total\":");
    buf_addf(&b, "%lu,\"page\":%d,\"page_size\":%d}",
             (unsigned long)list.count, page, page_size);
    send_ok_raw(c, b.p);
    buf_free(&b);
    student_list_free(&list);
}

static void h_student_one(Database *db, web_sock_t c, int id, const Session *ss)
{
    Student *s;
    Buf      b;

    if (is_student_role(ss) && ss->ref_id != id) {
        send_errorf(c, 403, "FORBIDDEN", "学生账号只能查看本人信息");
        return;
    }
    s = student_find(db, id);
    if (s == NULL) {
        send_errorf(c, 404, "NOT_FOUND", "学生不存在（编号 %d）", id);
        return;
    }
    buf_init(&b);
    json_student(&b, db, s);
    send_ok_raw(c, b.p);
    buf_free(&b);
}

static void h_student_create(Database *db, web_sock_t c, const Request *rq,
                             const Session *ss)
{
    Student s;
    Status  st;
    Buf     err;
    Buf     b;

    if (ss->role != ROLE_ADMIN) {
        deny_if_student(c, ss);
        return;
    }
    memset(&s, 0, sizeof s);
    s.active = 1;
    s.enroll_year = 2026;
    buf_init(&err);
    if (!fill_student(db, rq->body, &s, &err)) {
        send_error(c, 400, "INVALID", err.p);
        buf_free(&err);
        return;
    }
    if (student_find_no(db, s.student_no) != NULL) {
        send_errorf(c, 409, "DUPLICATE", "学号「%s」已存在", s.student_no);
        buf_free(&err);
        return;
    }
    st = student_add(db, &s);
    if (st != STATUS_OK) {
        send_status_error(c, st, NULL);
        buf_free(&err);
        return;
    }
    /*
     * FR-20：给新学生配登录账号。
     * 这里原来调 auth_seed_defaults，而它旧实现在 users.count > 0 时直接返回，
     * 于是运行中新增的学生一个账号都拿不到——「新增后能登录」一直是假的。
     * 改调单学生版本，幂等且不受账号表是否为空影响。
     */
    auth_ensure_account(db, &s);
    audit_log(db, ss->username, "STUDENT_ADD", s.student_no);
    if (db_save(db) != STATUS_OK) {
        send_errorf(c, 500, "IO", "学生已加入内存但保存失败，请检查 data/ 目录权限");
        buf_free(&err);
        return;
    }
    buf_init(&b);
    json_student(&b, db, student_find(db, s.id));
    send_ok_raw(c, b.p);
    buf_free(&b);
    buf_free(&err);
}

static void h_student_update(Database *db, web_sock_t c, const Request *rq,
                             int id, const Session *ss)
{
    Student *cur;
    Student  s;
    Status   st;
    Buf      err;
    Buf      b;

    if (ss->role != ROLE_ADMIN) {
        deny_if_student(c, ss);
        return;
    }
    cur = student_find(db, id);
    if (cur == NULL) {
        send_errorf(c, 404, "NOT_FOUND", "学生不存在（编号 %d）", id);
        return;
    }
    s = *cur;
    buf_init(&err);
    if (!fill_student(db, rq->body, &s, &err)) {
        send_error(c, 400, "INVALID", err.p);
        buf_free(&err);
        return;
    }
    {
        Student *dup = student_find_no(db, s.student_no);

        if (dup != NULL && dup->id != id) {
            send_errorf(c, 409, "DUPLICATE", "学号「%s」已被 %s 使用",
                       s.student_no, dup->name);
            buf_free(&err);
            return;
        }
    }
    st = student_update(db, &s);
    if (st != STATUS_OK) {
        send_status_error(c, st, NULL);
        buf_free(&err);
        return;
    }
    audit_log(db, ss->username, "STUDENT_UPDATE", s.student_no);
    if (db_save(db) != STATUS_OK) {
        send_errorf(c, 500, "IO", "修改已生效但保存失败，请检查 data/ 目录权限");
        buf_free(&err);
        return;
    }
    buf_init(&b);
    json_student(&b, db, student_find(db, id));
    send_ok_raw(c, b.p);
    buf_free(&b);
    buf_free(&err);
}

static void h_student_delete(Database *db, web_sock_t c, int id, const Session *ss)
{
    Student   *s;
    ScoreList  scores;
    int        nscore;
    Status     st;

    if (is_student_role(ss)) {
        deny_if_student(c, ss);
        return;
    }
    s = student_find(db, id);
    if (s == NULL) {
        send_errorf(c, 404, "NOT_FOUND", "学生不存在（编号 %d）", id);
        return;
    }
    /* 用服务层查询统计成绩条数，不直接遍历 db->scores 数组 */
    score_list_init(&scores);
    score_list_student(db, id, &scores);
    nscore = (int)scores.count;
    score_list_free(&scores);

    if (nscore > 0) {
        send_errorf(c, 409, "STATE",
                    "该生已有 %d 条成绩记录，请先删除成绩再删学生", nscore);
        return;
    }
    {
        char no[CODE_LEN];

        safe_strcpy(no, sizeof no, s->student_no);
        st = student_remove(db, id);
        if (st != STATUS_OK) {
            send_status_error(c, st, NULL);
            return;
        }
        audit_log(db, ss->username, "STUDENT_REMOVE", no);
    }
    if (db_save(db) != STATUS_OK) {
        send_errorf(c, 500, "IO", "删除已生效但保存失败，请检查 data/ 目录权限");
        return;
    }
    send_ok_raw(c, "null");
}

/* GET /api/stats/overview/<id>?term= 学生学业概览（FR-29） */
static void h_stats_overview(Database *db, web_sock_t c, const char *query,
                             int id, const Session *ss)
{
    StudentOverview ov;
    char            term[TERM_LEN];
    char            msg[160];
    const Student  *s;
    Status          st;
    Buf             b;

    if (is_student_role(ss) && ss->ref_id != id) {
        send_errorf(c, 403, "FORBIDDEN", "学生账号只能查看本人的学业概览");
        return;
    }
    s = student_find(db, id);
    if (s == NULL) {
        send_errorf(c, 404, "NOT_FOUND", "学生不存在（编号 %d）", id);
        return;
    }
    memset(term, 0, sizeof term);
    qparam(query, "term", term, sizeof term);
    st = stats_student_overview(db, id, term, &ov);
    if (st != STATUS_OK) {
        send_errorf(c, 404, "NOT_FOUND",
                    "学生「%s」在%s暂无成绩，无法生成学业概览",
                    s->name, (term[0] != '\0') ? term : "所选范围");
        return;
    }

    if (ov.failed_count > 0) {
        snprintf(msg, sizeof msg, "当前有 %d 门课程未通过", ov.failed_count);
    } else {
        snprintf(msg, sizeof msg, "本学期无挂科");
    }

    buf_init(&b);
    buf_addf(&b, "{\"student_id\":%d,\"student_no\":", id);
    buf_json_str(&b, s->student_no);
    buf_adds(&b, ",\"name\":");
    buf_json_str(&b, s->name);
    buf_addf(&b, ",\"course_count\":%d,\"failed\":%d",
             ov.course_count, ov.failed_count);
    buf_addf(&b, ",\"credits_earned\":%.1f,\"credits_total\":%.1f",
             ov.credits_earned, ov.credits_total);
    buf_addf(&b, ",\"weighted_average\":%.2f,\"gpa\":%.2f", 
             ov.weighted_average, ov.gpa);
    buf_addf(&b, ",\"rank\":%d,\"class_size\":%d", ov.rank, ov.class_size);
    buf_adds(&b, ",\"warning\":");
    buf_json_str(&b, msg);
    buf_addc(&b, '}');
    send_ok_raw(c, b.p);
    buf_free(&b);
}

/* ---------- 学生批量操作（FR-28） ---------- */

/* 从 {"ids":[1,2,3]} 里读 id 列表，返回条数；调用方 free */
static size_t json_int_array(const char *json, const char *key, int **out)
{
    const char *arr = json_value_ptr(json, key);
    const char *cur;
    int        *ids = NULL;
    size_t      cap = 0;
    size_t      n = 0;

    *out = NULL;
    if (arr == NULL) {
        return 0;
    }
    arr = json_ws(arr);
    if (*arr != '[') {
        return 0;
    }
    cur = arr + 1;
    for (;;) {
        char           digits[64];
        const char    *p = json_ws(cur);
        size_t         len = 0;
        int            v;

        if (*p == ']' || *p == '\0') {
            break;
        }
        if (*p == ',') {
            cur = p + 1;
            continue;
        }
        while ((*p >= '0' && *p <= '9') || *p == '-') {
            if (len + 1 < sizeof digits) {
                digits[len++] = *p;
            }
            p++;
        }
        digits[len] = '\0';
        if (len == 0 || !parse_int(digits, &v)) {
            break;
        }
        if (n >= cap) {
            size_t ncap = (cap == 0) ? 16 : cap * 2;
            int   *tmp = (int *)realloc(ids, ncap * sizeof *tmp);

            if (tmp == NULL) {
                free(ids);
                return 0;
            }
            ids = tmp;
            cap = ncap;
        }
        ids[n++] = v;
        cur = p;
    }
    *out = ids;
    return n;
}

/* POST /api/students/batch-delete { ids:[...] }：有成绩的跳过并说明原因 */
static void h_students_batch_delete(Database *db, web_sock_t c,
                                    const Request *rq, const Session *ss)
{
    int    *ids = NULL;
    size_t  n;
    size_t  i;
    int     deleted = 0;
    Buf     b;
    int     first = 1;

    if (is_student_role(ss)) {
        deny_if_student(c, ss);
        return;
    }
    n = json_int_array(rq->body, "ids", &ids);
    if (n == 0) {
        send_errorf(c, 400, "INVALID", "请先勾选要删除的学生（ids 为空）");
        return;
    }

    buf_init(&b);
    buf_adds(&b, "{\"deleted\":");
    /* 先收集跳过原因，最后连同 deleted 一起返回 */
    {
        Buf skipped;

        buf_init(&skipped);
        buf_adds(&skipped, ",\"skipped\":[");
        for (i = 0; i < n; i++) {
            Student   *st = student_find(db, ids[i]);
            ScoreList  scores;
            int        nscore;
            Status     rc;

            if (st == NULL) {
                if (!first) {
                    buf_addc(&skipped, ',');
                }
                first = 0;
                buf_adds(&skipped, "{\"id\":");
                buf_addf(&skipped, "%d", ids[i]);
                buf_adds(&skipped, ",\"reason\":\"学生不存在\"}");
                continue;
            }
            score_list_init(&scores);
            score_list_student(db, ids[i], &scores);
            nscore = (int)scores.count;
            score_list_free(&scores);
            if (nscore > 0) {
                if (!first) {
                    buf_addc(&skipped, ',');
                }
                first = 0;
                buf_adds(&skipped, "{\"id\":");
                buf_addf(&skipped, "%d,\"student_no\":", ids[i]);
                buf_json_str(&skipped, st->student_no);
                buf_addf(&skipped, ",\"reason\":\"有 %d 条成绩\"}", nscore);
                continue;
            }
            rc = student_remove(db, ids[i]);
            if (rc != STATUS_OK) {
                if (!first) {
                    buf_addc(&skipped, ',');
                }
                first = 0;
                buf_adds(&skipped, "{\"id\":");
                buf_addf(&skipped, "%d,\"reason\":\"删除失败\"}", ids[i]);
                continue;
            }
            deleted++;
        }
        buf_addc(&skipped, ']');
        buf_addf(&b, "%d", deleted);
        buf_adds(&b, skipped.p);
        buf_free(&skipped);
    }
    buf_addc(&b, '}');

    if (deleted > 0) {
        char detail[64];

        snprintf(detail, sizeof detail, "删除 %d 名", deleted);
        audit_log(db, ss->username, "STUDENT_BATCH_DELETE", detail);
        if (db_save(db) != STATUS_OK) {
            buf_free(&b);
            send_errorf(c, 500, "IO", "删除已生效但保存失败，请检查 data/ 目录权限");
            return;
        }
    }
    send_ok_raw(c, b.p);
    buf_free(&b);
    free(ids);
}

/* POST /api/students/batch-update { ids:[...], class_id }：整批改班级 */
static void h_students_batch_update(Database *db, web_sock_t c,
                                    const Request *rq, const Session *ss)
{
    int    *ids = NULL;
    size_t  n;
    size_t  i;
    int     class_id = 0;
    int     updated = 0;
    Status  st;

    if (is_student_role(ss)) {
        deny_if_student(c, ss);
        return;
    }
    if (!json_int(rq->body, "class_id", &class_id) || class_id <= 0) {
        send_errorf(c, 400, "INVALID", "请选择目标班级");
        return;
    }
    if (cls_find(db, class_id) == NULL) {
        send_errorf(c, 404, "NOT_FOUND", "班级不存在（编号 %d）", class_id);
        return;
    }
    n = json_int_array(rq->body, "ids", &ids);
    if (n == 0) {
        send_errorf(c, 400, "INVALID", "请先勾选学生（ids 为空）");
        return;
    }
    for (i = 0; i < n; i++) {
        Student *src = student_find(db, ids[i]);
        Student  s;

        if (src == NULL) {
            continue;
        }
        s = *src;               /* 复制一份再改，避免直接动库内结构 */
        s.class_id = class_id;
        st = student_update(db, &s);
        if (st != STATUS_OK) {
            free(ids);
            send_errorf(c, 400, "INVALID", "第 %lu 名更新失败（%s）",
                        (unsigned long)i + 1, status_text(st));
            return;
        }
        updated++;
    }

    {
        char detail[64];

        snprintf(detail, sizeof detail, "转入班级 %d，共 %d 人", class_id, updated);
        audit_log(db, ss->username, "STUDENT_BATCH_UPDATE", detail);
    }
    if (db_save(db) != STATUS_OK) {
        free(ids);
        send_errorf(c, 500, "IO", "更新已生效但保存失败，请检查 data/ 目录权限");
        return;
    }
    free(ids);

    {
        Buf b;

        buf_init(&b);
        buf_addf(&b, "{\"updated\":%d}", updated);
        send_ok_raw(c, b.p);
        buf_free(&b);
    }
}

/* ---------- 备份与恢复（FR-26） ---------- */

/* GET /api/backup/status：五张表 .bak 的时间与大小 */
static void h_backup_status(Database *db, web_sock_t c, const Session *ss)
{
    static const char *names[5] = {
        "classes.tsv", "students.tsv", "courses.tsv", "scores.tsv", "users.tsv"
    };
    char   path[PATH_LEN];
    char   bak[PATH_LEN + 8];
    char   when[32];
    size_t i;
    Buf    b;

    if (is_student_role(ss)) {
        deny_if_student(c, ss);
        return;
    }
    buf_init(&b);
    buf_adds(&b, "{\"items\":[");
    for (i = 0; i < 5; i++) {
        struct stat st;
        long        size = -1;
        int         exist = 0;

        db_data_path(db, names[i], path, sizeof path);
        snprintf(bak, sizeof bak, "%s.bak", path);
        memset(&st, 0, sizeof st);
        if (stat(bak, &st) == 0) {
            struct tm *tmv = localtime(&st.st_mtime);

            exist = 1;
            size = (long)st.st_size;
            if (tmv != NULL) {
                strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", tmv);
            }
        } else {
            when[0] = '\0';
        }
        if (i > 0) {
            buf_addc(&b, ',');
        }
        buf_adds(&b, "{\"file\":");
        buf_json_str(&b, names[i]);
        buf_addf(&b, ",\"exists\":%d,\"size\":%ld", exist, size);
        buf_adds(&b, ",\"time\":");
        buf_json_str(&b, when);
        buf_addc(&b, '}');
    }
    buf_adds(&b, "]}");
    send_ok_raw(c, b.p);
    buf_free(&b);
}

/* POST /api/backup/restore：把 .bak 覆盖回主表并重载 */
static void h_backup_restore(Database *db, web_sock_t c, const Request *rq,
                             const Session *ss)
{
    char confirm[16];

    if (is_student_role(ss)) {
        deny_if_student(c, ss);
        return;
    }
    memset(confirm, 0, sizeof confirm);
    if (!json_string(rq->body, "confirm", confirm, sizeof confirm) ||
        strcmp(confirm, "RESTORE") != 0) {
        send_errorf(c, 400, "INVALID", "恢复是危险操作：请在 body 里带 confirm=\"RESTORE\"");
        return;
    }

    /*
     * 不能先 db_save：save 会用当前内容覆盖 .bak，把要恢复的那一版冲掉
     * （改一次分之后再恢复就变成"恢复成改后的样子"）。
     * 改为把当前五张表另存为 .restore 快照，再让 .bak 覆盖主表。
     */
    {
        static const char *names[5] = {
            "classes.tsv", "students.tsv", "courses.tsv", "scores.tsv", "users.tsv"
        };
        char   src[PATH_LEN];
        char   dst[PATH_LEN + 8];
        size_t i;

        for (i = 0; i < 5; i++) {
            db_data_path(db, names[i], src, sizeof src);
            snprintf(dst, sizeof dst, "%s.restore", src);
            copy_file(src, dst);          /* 失败不阻断，快照只是保险 */
        }
    }
    if (!restore_from_bak(db)) {
        send_errorf(c, 500, "IO", "恢复失败：部分 .bak 缺失或不可读");
        return;
    }
    audit_log(db, ss->username, "RESTORE", "从 .bak 恢复五张表");
    if (db_save(db) != STATUS_OK) {
        send_errorf(c, 500, "IO", "已恢复但保存失败，请检查 data/ 目录权限");
        return;
    }
    send_ok_raw(c, "{\"restored\":true}");
}

/* ---------- 账号（FR-21） ---------- */

static void h_users_list(Database *db, web_sock_t c, const Request *rq,
                         const Session *ss)
{
    char     keyword[128];
    int      page = 1;
    int      page_size;
    UserList list;
    size_t   start;
    size_t   end;
    size_t   i;
    Buf      b;

    if (is_student_role(ss)) {
        deny_if_student(c, ss);
        return;
    }

    memset(keyword, 0, sizeof keyword);
    qparam(rq->query, "keyword", keyword, sizeof keyword);
    qparam_int(rq->query, "page", &page);

    user_list_init(&list);
    if (auth_user_list(db, keyword, &list) != STATUS_OK) {
        user_list_free(&list);
        send_errorf(c, 500, "MEMORY", "读取账号列表失败：内存不足");
        return;
    }

    page_size = page_size_of(rq->query);
    page_window(list.count, page, page_size, &start, &end, &page);

    buf_init(&b);
    buf_adds(&b, "{\"items\":[");
    for (i = start; i < end; i++) {
        if (i > start) {
            buf_addc(&b, ',');
        }
        json_user(&b, db, &list.items[i]);
    }
    buf_adds(&b, "],\"total\":");
    buf_addf(&b, "%lu", (unsigned long)list.count);
    buf_addf(&b, ",\"page\":%d,\"page_size\":%d}", page, page_size);
    send_ok_raw(c, b.p);
    buf_free(&b);
    user_list_free(&list);
}

/* POST /api/users/<id>/reset：管理员重置口令，body 里 password 缺省为 123456 */
static void h_user_reset(Database *db, web_sock_t c, const Request *rq, int id,
                         const Session *ss)
{
    char        pwd[64];
    char        name[CODE_LEN];
    const User *u;
    Status      st;
    Buf         b;

    if (is_student_role(ss)) {
        deny_if_student(c, ss);
        return;
    }

    u = auth_find_user(db, id);
    if (u == NULL) {
        send_errorf(c, 404, "NOT_FOUND", "账号不存在（编号 %d）", id);
        return;
    }
    safe_strcpy(name, sizeof name, u->username);

    if (!json_string(rq->body, "password", pwd, sizeof pwd) || pwd[0] == '\0') {
        safe_strcpy(pwd, sizeof pwd, "123456");   /* 缺省口令，与首次建号保持一致 */
    }
    if (strlen(pwd) < 6) {
        send_errorf(c, 400, "INVALID", "新口令至少 6 位，当前 %lu 位",
                    (unsigned long)strlen(pwd));
        return;
    }

    st = auth_reset_password(db, id, pwd);
    if (st != STATUS_OK) {
        send_status_error(c, st, NULL);
        return;
    }

    audit_log(db, ss->username, "USER_RESET", name);
    if (db_save(db) != STATUS_OK) {
        send_errorf(c, 500, "IO", "口令已重置但保存失败，请检查 data/ 目录权限");
        return;
    }
    session_drop_user(id);              /* 旧会话立即失效，防止被重置者继续用旧 token */

    buf_init(&b);
    buf_adds(&b, "{\"username\":");
    buf_json_str(&b, name);
    buf_adds(&b, ",\"password\":");
    buf_json_str(&b, pwd);
    buf_addc(&b, '}');
    send_ok_raw(c, b.p);
    buf_free(&b);
}

/* POST /api/users/<id>/toggle：启用/停用翻转 */
static void h_user_toggle(Database *db, web_sock_t c, int id, const Session *ss)
{
    char        name[CODE_LEN];
    char        detail[CODE_LEN + 16];
    const User *u;
    int         active;
    Status      st;
    Buf         b;

    if (is_student_role(ss)) {
        deny_if_student(c, ss);
        return;
    }

    u = auth_find_user(db, id);
    if (u == NULL) {
        send_errorf(c, 404, "NOT_FOUND", "账号不存在（编号 %d）", id);
        return;
    }
    safe_strcpy(name, sizeof name, u->username);
    active = u->active ? 0 : 1;

    st = auth_set_active(db, id, active);
    if (st == STATUS_ERR_STATE) {
        send_errorf(c, 400, "INVALID", "管理员账号不能停用，否则没人能再登录");
        return;
    }
    if (st != STATUS_OK) {
        send_status_error(c, st, NULL);
        return;
    }

    snprintf(detail, sizeof detail, "%s %s", active ? "启用" : "停用", name);
    audit_log(db, ss->username, "USER_TOGGLE", detail);
    if (db_save(db) != STATUS_OK) {
        send_errorf(c, 500, "IO", "状态已改但保存失败，请检查 data/ 目录权限");
        return;
    }
    if (!active) {
        session_drop_user(id);
    }

    buf_init(&b);
    buf_addf(&b, "{\"id\":%d,\"username\":", id);
    buf_json_str(&b, name);
    buf_addf(&b, ",\"active\":%d}", active);
    send_ok_raw(c, b.p);
    buf_free(&b);
}

/* ---------- 班级 ---------- */

static void h_classes_list(Database *db, web_sock_t c, const Request *rq,
                           const Session *ss)
{
    char      keyword[128];
    int       page = 1;
    int       page_size = WEB_PAGE_SIZE;
    ClassList list;
    size_t    start;
    size_t    end;
    size_t    i;
    Buf       b;

    if (is_student_role(ss)) {
        deny_if_student(c, ss);
        return;
    }
    memset(keyword, 0, sizeof keyword);
    qparam(rq->query, "keyword", keyword, sizeof keyword);
    qparam_int(rq->query, "page", &page);

    class_list_init(&list);
    if (cls_list(db, keyword, &list) != STATUS_OK) {
        class_list_free(&list);
        send_errorf(c, 500, "MEMORY", "读取班级列表失败：内存不足");
        return;
    }
    qsort(list.items, list.count, sizeof list.items[0], cmp_class_name);
    page_size = page_size_of(rq->query);
    page_window(list.count, page, page_size, &start, &end, &page);

    buf_init(&b);
    buf_adds(&b, "{\"items\":[");
    for (i = start; i < end; i++) {
        if (i > start) {
            buf_addc(&b, ',');
        }
        json_class(&b, &list.items[i], cls_student_count(db, list.items[i].id));
    }
    buf_adds(&b, "],\"total\":");
    buf_addf(&b, "%lu", (unsigned long)list.count);
    buf_addf(&b, ",\"page\":%d,\"page_size\":%d}", page, page_size);
    send_ok_raw(c, b.p);
    buf_free(&b);
    class_list_free(&list);
}

static void h_class_create(Database *db, web_sock_t c, const Request *rq,
                           const Session *ss)
{
    Class  cls;
    Class *dup;
    Buf    err;
    Buf    b;

    if (is_student_role(ss)) {
        deny_if_student(c, ss);
        return;
    }
    memset(&cls, 0, sizeof cls);
    cls.grade_year = 2026;
    buf_init(&err);
    if (!fill_class(rq->body, &cls, &err)) {
        send_error(c, 400, "INVALID", err.p);
        buf_free(&err);
        return;
    }
    dup = cls_find_name(db, cls.name);
    if (dup != NULL) {
        send_errorf(c, 409, "DUPLICATE", "班级名「%s」已存在", cls.name);
        buf_free(&err);
        return;
    }
    if (cls_add(db, &cls) != STATUS_OK) {
        send_errorf(c, 500, "IO", "新增班级失败");
        buf_free(&err);
        return;
    }
    audit_log(db, ss->username, "CLASS_ADD", cls.name);
    if (db_save(db) != STATUS_OK) {
        send_errorf(c, 500, "IO", "班级已加入内存但保存失败，请检查 data/ 目录权限");
        buf_free(&err);
        return;
    }
    buf_init(&b);
    {
        Class *created = cls_find(db, cls.id);

        if (created != NULL) {
            json_class(&b, created, 0);
        } else {
            buf_adds(&b, "null");
        }
    }
    send_ok_raw(c, b.p);
    buf_free(&b);
    buf_free(&err);
}

static void h_class_update(Database *db, web_sock_t c, const Request *rq,
                           int id, const Session *ss)
{
    Class *cur;
    Class  cls;
    Buf    err;
    Buf    b;

    if (is_student_role(ss)) {
        deny_if_student(c, ss);
        return;
    }
    cur = cls_find(db, id);
    if (cur == NULL) {
        send_errorf(c, 404, "NOT_FOUND", "班级不存在（编号 %d）", id);
        return;
    }
    cls = *cur;
    buf_init(&err);
    if (!fill_class(rq->body, &cls, &err)) {
        send_error(c, 400, "INVALID", err.p);
        buf_free(&err);
        return;
    }
    {
        Class *dup = cls_find_name(db, cls.name);

        if (dup != NULL && dup->id != id) {
            send_errorf(c, 409, "DUPLICATE", "班级名「%s」已存在", cls.name);
            buf_free(&err);
            return;
        }
    }
    if (cls_update(db, &cls) != STATUS_OK) {
        send_errorf(c, 400, "INVALID", "班级信息不合法，请检查后重试");
        buf_free(&err);
        return;
    }
    audit_log(db, ss->username, "CLASS_UPDATE", cls.name);
    if (db_save(db) != STATUS_OK) {
        send_errorf(c, 500, "IO", "修改已生效但保存失败，请检查 data/ 目录权限");
        buf_free(&err);
        return;
    }
    buf_init(&b);
    json_class(&b, cls_find(db, id), cls_student_count(db, id));
    send_ok_raw(c, b.p);
    buf_free(&b);
    buf_free(&err);
}

static void h_class_delete(Database *db, web_sock_t c, int id, const Session *ss)
{
    Class *cl;
    int    n;

    if (is_student_role(ss)) {
        deny_if_student(c, ss);
        return;
    }
    cl = cls_find(db, id);
    if (cl == NULL) {
        send_errorf(c, 404, "NOT_FOUND", "班级不存在（编号 %d）", id);
        return;
    }
    n = cls_student_count(db, id);
    if (n > 0) {
        send_errorf(c, 409, "STATE", "该班级还有 %d 名学生，请先转移或删除这些学生", n);
        return;
    }
    {
        char name[NAME_LEN];

        safe_strcpy(name, sizeof name, cl->name);
        if (cls_remove(db, id) != STATUS_OK) {
            send_errorf(c, 409, "STATE", "该班级还有学生，无法删除");
            return;
        }
        audit_log(db, ss->username, "CLASS_REMOVE", name);
    }
    if (db_save(db) != STATUS_OK) {
        send_errorf(c, 500, "IO", "删除已生效但保存失败，请检查 data/ 目录权限");
        return;
    }
    send_ok_raw(c, "null");
}

/* ---------- 课程 ---------- */

static void h_courses_list(Database *db, web_sock_t c, const Request *rq,
                           const Session *ss)
{
    char       keyword[128];
    char       term[TERM_LEN];
    char       sort[16];
    int        page = 1;
    int        page_size = WEB_PAGE_SIZE;
    CourseList list;
    size_t     start;
    size_t     end;
    size_t     i;
    Buf        b;

    if (ss->role == ROLE_STUDENT) {
        deny_if_student(c, ss);
        return;
    }
    memset(keyword, 0, sizeof keyword);
    memset(term, 0, sizeof term);
    qparam(rq->query, "keyword", keyword, sizeof keyword);
    qparam(rq->query, "term", term, sizeof term);
    qparam_int(rq->query, "page", &page);
    if (!qparam(rq->query, "sort", sort, sizeof sort)) {
        safe_strcpy(sort, sizeof sort, "no");
    }

    course_list_init(&list);
    if (course_list(db, keyword, term, &list) != STATUS_OK) {
        course_list_free(&list);
        send_errorf(c, 500, "MEMORY", "读取课程列表失败：内存不足");
        return;
    }
    if (ss->role == ROLE_TEACHER) {
        size_t out = 0;
        for (i = 0; i < list.count; i++) {
            if (strcmp(list.items[i].teacher, ss->username) == 0) {
                list.items[out++] = list.items[i];
            }
        }
        list.count = out;
    }
    if (strcmp(sort, "name") == 0) {
        qsort(list.items, list.count, sizeof list.items[0], cmp_course_name);
    } else if (strcmp(sort, "credit") == 0) {
        qsort(list.items, list.count, sizeof list.items[0], cmp_course_credit);
    } else {
        qsort(list.items, list.count, sizeof list.items[0], cmp_course_no);
    }
    page_size = page_size_of(rq->query);
    page_window(list.count, page, page_size, &start, &end, &page);

    buf_init(&b);
    buf_adds(&b, "{\"items\":[");
    for (i = start; i < end; i++) {
        if (i > start) {
            buf_addc(&b, ',');
        }
        json_course(&b, &list.items[i]);
    }
    buf_adds(&b, "],\"total\":");
    buf_addf(&b, "%lu", (unsigned long)list.count);
    buf_addf(&b, ",\"page\":%d,\"page_size\":%d}", page, page_size);
    send_ok_raw(c, b.p);
    buf_free(&b);
    course_list_free(&list);
}

static void h_course_create(Database *db, web_sock_t c, const Request *rq,
                            const Session *ss)
{
    Course  co;
    Status  st;
    Buf     err;
    Buf     b;

    if (is_student_role(ss)) {
        deny_if_student(c, ss);
        return;
    }
    memset(&co, 0, sizeof co);
    co.category = CATEGORY_REQUIRED;
    buf_init(&err);
    if (!fill_course(rq->body, &co, &err)) {
        send_error(c, 400, "INVALID", err.p);
        buf_free(&err);
        return;
    }
    if (course_find_no(db, co.course_no) != NULL) {
        send_errorf(c, 409, "DUPLICATE", "课程号「%s」已存在", co.course_no);
        buf_free(&err);
        return;
    }
    st = course_add(db, &co);
    if (st != STATUS_OK) {
        if (st == STATUS_ERR_INVALID) {
            send_error(c, 400, "INVALID",
                       "课程信息不合法：请检查学期格式（YYYY-YYYY-N）与学分范围");
        } else {
            send_status_error(c, st, NULL);
        }
        buf_free(&err);
        return;
    }
    audit_log(db, ss->username, "COURSE_ADD", co.course_no);
    if (db_save(db) != STATUS_OK) {
        send_errorf(c, 500, "IO", "课程已加入内存但保存失败，请检查 data/ 目录权限");
        buf_free(&err);
        return;
    }
    buf_init(&b);
    json_course(&b, course_find(db, co.id));
    send_ok_raw(c, b.p);
    buf_free(&b);
    buf_free(&err);
}

static void h_course_update(Database *db, web_sock_t c, const Request *rq,
                            int id, const Session *ss)
{
    Course *cur;
    Course  co;
    Buf     err;
    Buf     b;

    if (is_student_role(ss)) {
        deny_if_student(c, ss);
        return;
    }
    cur = course_find(db, id);
    if (cur == NULL) {
        send_errorf(c, 404, "NOT_FOUND", "课程不存在（编号 %d）", id);
        return;
    }
    co = *cur;
    buf_init(&err);
    if (!fill_course(rq->body, &co, &err)) {
        send_error(c, 400, "INVALID", err.p);
        buf_free(&err);
        return;
    }
    {
        Course *dup = course_find_no(db, co.course_no);

        if (dup != NULL && dup->id != id) {
            send_errorf(c, 409, "DUPLICATE", "课程号「%s」已存在", co.course_no);
            buf_free(&err);
            return;
        }
    }
    if (course_update(db, &co) != STATUS_OK) {
        send_error(c, 400, "INVALID",
                   "课程信息不合法：请检查学期格式（YYYY-YYYY-N）与学分范围");
        buf_free(&err);
        return;
    }
    audit_log(db, ss->username, "COURSE_UPDATE", co.course_no);
    if (db_save(db) != STATUS_OK) {
        send_errorf(c, 500, "IO", "修改已生效但保存失败，请检查 data/ 目录权限");
        buf_free(&err);
        return;
    }
    buf_init(&b);
    json_course(&b, course_find(db, id));
    send_ok_raw(c, b.p);
    buf_free(&b);
    buf_free(&err);
}

static void h_course_delete(Database *db, web_sock_t c, int id, const Session *ss)
{
    Course    *co;
    ScoreList  scores;
    int        nscore;

    if (ss->role != ROLE_ADMIN) {
        deny_if_student(c, ss);
        return;
    }
    co = course_find(db, id);
    if (co == NULL) {
        send_errorf(c, 404, "NOT_FOUND", "课程不存在（编号 %d）", id);
        return;
    }
    score_list_init(&scores);
    score_list_course(db, id, &scores);
    nscore = (int)scores.count;
    score_list_free(&scores);

    if (nscore > 0) {
        send_errorf(c, 409, "STATE",
                    "该课程已有 %d 条成绩记录，请先删除成绩再删课程", nscore);
        return;
    }
    {
        char no[CODE_LEN];

        safe_strcpy(no, sizeof no, co->course_no);
        if (course_remove(db, id) != STATUS_OK) {
            send_errorf(c, 409, "STATE", "该课程已有成绩，无法删除");
            return;
        }
        audit_log(db, ss->username, "COURSE_REMOVE", no);
    }
    if (db_save(db) != STATUS_OK) {
        send_errorf(c, 500, "IO", "删除已生效但保存失败，请检查 data/ 目录权限");
        return;
    }
    send_ok_raw(c, "null");
}

/* ---------- 成绩 ---------- */

static void h_scores_get(Database *db, web_sock_t c, const Request *rq,
                         const Session *ss)
{
    int       student_id = 0;
    int       course_id = 0;
    ScoreList list;
    size_t    i;
    Buf       b;

    if (!qparam_int(rq->query, "student_id", &student_id) &&
        !qparam_int(rq->query, "course_id", &course_id)) {
        send_errorf(c, 400, "INVALID", "请提供 student_id 或 course_id");
        return;
    }
    if (ss->role == ROLE_STUDENT) {
        if (student_id <= 0 || student_id != ss->ref_id) {
            send_errorf(c, 403, "FORBIDDEN", "学生账号只能查看本人成绩");
            return;
        }
    }
    if (ss->role == ROLE_TEACHER && student_id > 0) {
        send_errorf(c, 403, "FORBIDDEN", "教师只能按本人任教课程查看成绩");
        return;
    }

    score_list_init(&list);
    if (student_id > 0) {
        if (student_find(db, student_id) == NULL) {
            score_list_free(&list);
            send_errorf(c, 404, "NOT_FOUND", "学生不存在（编号 %d）", student_id);
            return;
        }
        score_list_student(db, student_id, &list);
        qsort(list.items, list.count, sizeof list.items[0], cmp_score_course_no);
    } else {
        Course *co = course_find(db, course_id);
        if (co == NULL) {
            score_list_free(&list);
            send_errorf(c, 404, "NOT_FOUND", "课程不存在（编号 %d）", course_id);
            return;
        }
        if (ss->role == ROLE_TEACHER && strcmp(co->teacher, ss->username) != 0) {
            score_list_free(&list);
            send_errorf(c, 403, "FORBIDDEN", "只能查看本人任教课程成绩");
            return;
        }
        score_list_course(db, course_id, &list);
        qsort(list.items, list.count, sizeof list.items[0], cmp_score_final_desc);
    }

    buf_init(&b);
    buf_adds(&b, "{\"items\":[");
    for (i = 0; i < list.count; i++) {
        if (i > 0) {
            buf_addc(&b, ',');
        }
        json_score(&b, db, &list.items[i]);
    }
    buf_adds(&b, "],\"total\":");
    buf_addf(&b, "%lu}", (unsigned long)list.count);
    send_ok_raw(c, b.p);
    buf_free(&b);
    score_list_free(&list);
}

static void h_score_set(Database *db, web_sock_t c, const Request *rq,
                        const Session *ss)
{
    int     student_id = 0;
    int     course_id = 0;
    int     status = SCORE_NORMAL;
    double  usual = 0.0;
    double  exam = 0.0;
    Student *stu;
    Course  *co;
    Score   *saved;
    Status   st;
    Buf      b;

    if (ss->role == ROLE_STUDENT) {
        deny_if_student(c, ss);
        return;
    }
    if (!json_int(rq->body, "student_id", &student_id)) {
        send_errorf(c, 400, "INVALID", "请选择学生");
        return;
    }
    if (!json_int(rq->body, "course_id", &course_id)) {
        send_errorf(c, 400, "INVALID", "请选择课程");
        return;
    }
    stu = student_find(db, student_id);
    if (stu == NULL) {
        send_errorf(c, 404, "NOT_FOUND", "学生不存在（编号 %d）", student_id);
        return;
    }
    co = course_find(db, course_id);
    if (co == NULL) {
        send_errorf(c, 404, "NOT_FOUND", "课程不存在（编号 %d）", course_id);
        return;
    }
    if (ss->role == ROLE_TEACHER && strcmp(co->teacher, ss->username) != 0) {
        send_errorf(c, 403, "FORBIDDEN", "只能管理本人任教课程成绩");
        return;
    }
    /* status 缺省为 0（正常）；给了非法值直接拒，不猜 */
    if (json_int(rq->body, "status", &status) && !score_status_valid(status)) {
        send_errorf(c, 400, "INVALID",
                    "状态只能是 0 正常 / 1 缺考 / 2 缓考 / 3 免修 / 4 违纪");
        return;
    }

    /*
     * FR-25：非「正常」状态不需要分数，前端可能根本不传；
     * 正常状态下分数是必填且必须落在 0~100。
     */
    if (status == SCORE_NORMAL) {
        if (!json_double(rq->body, "usual", &usual)) {
            send_errorf(c, 400, "INVALID", "平时分必须是 0 到 100 之间的数字");
            return;
        }
        if (!json_double(rq->body, "exam", &exam)) {
            send_errorf(c, 400, "INVALID", "期末分必须是 0 到 100 之间的数字");
            return;
        }
        if (usual < SCORE_MIN || usual > SCORE_MAX) {
            send_errorf(c, 400, "INVALID",
                        "平时分 %g 超出范围：必须在 0 到 100 之间", usual);
            return;
        }
        if (exam < SCORE_MIN || exam > SCORE_MAX) {
            send_errorf(c, 400, "INVALID",
                        "期末分 %g 超出范围：必须在 0 到 100 之间", exam);
            return;
        }
    }

    st = score_set_full(db, student_id, course_id, usual, exam, status,
                        ss->username, 1);
    if (st != STATUS_OK) {
        if (st == STATUS_ERR_INVALID) {
            send_errorf(c, 400, "INVALID", "分数不合法：必须在 0 到 100 之间");
        } else {
            send_status_error(c, st, NULL);
        }
        return;
    }
    saved = score_find(db, student_id, course_id);
    audit_log(db, ss->username, "SCORE_SET", stu->student_no);
    if (db_save(db) != STATUS_OK) {
        send_errorf(c, 500, "IO", "成绩已录入但保存失败，请检查 data/ 目录权限");
        return;
    }

    buf_init(&b);
    buf_adds(&b, "{\"final_score\":");
    buf_addf(&b, "%.1f", (saved != NULL) ? saved->final_score : score_final(usual, exam));
    buf_addf(&b, ",\"status\":%d", (saved != NULL) ? saved->status : status);
    buf_adds(&b, ",\"status_text\":");
    buf_json_str(&b, score_status_text((saved != NULL) ? saved->status : status));
    buf_adds(&b, ",\"grade\":");
    buf_json_str(&b, (status == SCORE_NORMAL)
                     ? score_grade_text((saved != NULL) ? saved->final_score
                                                        : score_final(usual, exam))
                     : score_status_text(status));
    buf_adds(&b, ",\"updated_at\":");
    buf_json_str(&b, (saved != NULL) ? saved->updated_at : "");
    buf_addc(&b, '}');
    send_ok_raw(c, b.p);
    buf_free(&b);
}

/* GET /api/scores/history?student_no=&course_no= 改分留痕（FR-24） */
static void h_score_history(Database *db, web_sock_t c, const Request *rq,
                            const Session *ss)
{
    char              sno[CODE_LEN];
    char              cno[CODE_LEN];
    char              own[CODE_LEN];
    ScoreHistoryItem *items = NULL;
    size_t            n = 0;
    size_t            i;
    Status            st;
    Buf               b;

    memset(sno, 0, sizeof sno);
    memset(cno, 0, sizeof cno);
    qparam(rq->query, "student_no", sno, sizeof sno);
    qparam(rq->query, "course_no", cno, sizeof cno);

    if (ss->role == ROLE_TEACHER) {
        send_errorf(c, 403, "FORBIDDEN", "教师账号不能查看改分历史");
        return;
    }

    /* 学生只能看自己的历史：忽略传进来的学号，直接用会话里的 ref_id */
    if (is_student_role(ss)) {
        const Student *me = student_find(db, ss->ref_id);

        if (me == NULL) {
            send_errorf(c, 404, "NOT_FOUND", "未找到你的学生记录");
            return;
        }
        safe_strcpy(own, sizeof own, me->student_no);
        safe_strcpy(sno, sizeof sno, own);
    }

    st = score_history_list(db, sno, cno, &items, &n);
    if (st != STATUS_OK) {
        send_errorf(c, 500, "MEMORY", "读取改分历史失败");
        return;
    }

    buf_init(&b);
    buf_adds(&b, "{\"items\":[");
    for (i = 0; i < n; i++) {
        const ScoreHistoryItem *it = &items[i];

        if (i > 0) {
            buf_addc(&b, ',');
        }
        buf_adds(&b, "{\"time\":");
        buf_json_str(&b, it->time);
        buf_adds(&b, ",\"actor\":");
        buf_json_str(&b, it->actor);
        buf_adds(&b, ",\"action\":");
        buf_json_str(&b, it->action);
        buf_adds(&b, ",\"student_no\":");
        buf_json_str(&b, it->student_no);
        buf_adds(&b, ",\"course_no\":");
        buf_json_str(&b, it->course_no);
        buf_adds(&b, ",\"new_status\":");
        buf_json_str(&b, score_status_text(it->new_status));
        buf_addf(&b, ",\"new_usual\":%.1f,\"new_exam\":%.1f",
                 it->new_usual, it->new_exam);
        if (it->old_status < 0) {
            buf_adds(&b, ",\"old_exists\":0,\"old_status\":\"\","
                         "\"old_usual\":null,\"old_exam\":null");
        } else {
            buf_adds(&b, ",\"old_exists\":1,\"old_status\":");
            buf_json_str(&b, score_status_text(it->old_status));
            buf_addf(&b, ",\"old_usual\":%.1f,\"old_exam\":%.1f",
                     it->old_usual, it->old_exam);
        }
        buf_addc(&b, '}');
    }
    buf_addf(&b, "],\"total\":%lu}", (unsigned long)n);
    send_ok_raw(c, b.p);
    buf_free(&b);
    free(items);
}

/* ---------- 批量录分（FR-22） ---------- */

/* GET /api/scores/sheet?course_id=&term= 该课的学生名单与已录分数 */
static void h_score_sheet(Database *db, web_sock_t c, const Request *rq,
                          const Session *ss)
{
    int         course_id = 0;
    char        term[TERM_LEN];
    Course     *co;
    StudentList all;
    size_t      i;
    Buf         b;

    if (ss->role == ROLE_STUDENT) {
        deny_if_student(c, ss);
        return;
    }
    if (!qparam_int(rq->query, "course_id", &course_id) || course_id <= 0) {
        send_errorf(c, 400, "INVALID", "请选择课程");
        return;
    }
    co = course_find(db, course_id);
    if (co == NULL) {
        send_errorf(c, 404, "NOT_FOUND", "课程不存在（编号 %d）", course_id);
        return;
    }
    if (ss->role == ROLE_TEACHER && strcmp(co->teacher, ss->username) != 0) {
        send_errorf(c, 403, "FORBIDDEN", "只能查看本人任教课程成绩");
        return;
    }
    memset(term, 0, sizeof term);
    qparam(rq->query, "term", term, sizeof term);
    if (term[0] != '\0' && strcmp(co->term, term) != 0) {
        send_errorf(c, 404, "NOT_FOUND", "课程「%s」不在 %s，请先切换学期",
                    co->name, term);
        return;
    }

    /*
     * 名单口径：课程没有绑定班级，取全部在读学生（与统计口径一致）。
     * 已停用的学生不出现，避免"给离校生录分"这种怪操作。
     */
    student_list_init(&all);
    if (student_list(db, "", 0, &all) != STATUS_OK) {
        student_list_free(&all);
        send_errorf(c, 500, "MEMORY", "读取学生名单失败：内存不足");
        return;
    }
    if (all.count > 1) {
        qsort(all.items, all.count, sizeof all.items[0], cmp_student_no);
    }

    buf_init(&b);
    buf_addf(&b, "{\"course\":{\"id\":%d,\"course_no\":", co->id);
    buf_json_str(&b, co->course_no);
    buf_adds(&b, ",\"name\":");
    buf_json_str(&b, co->name);
    buf_addf(&b, ",\"credit\":%.1f,\"term\":", co->credit);
    buf_json_str(&b, co->term);
    buf_adds(&b, "},\"items\":[");

    for (i = 0; i < all.count; i++) {
        const Student *s = &all.items[i];
        const Score   *sc = score_find(db, s->id, course_id);
        Class         *cls = cls_find(db, s->class_id);

        if (i > 0) {
            buf_addc(&b, ',');
        }
        buf_addf(&b, "{\"student_id\":%d,\"student_no\":", s->id);
        buf_json_str(&b, s->student_no);
        buf_adds(&b, ",\"name\":");
        buf_json_str(&b, s->name);
        buf_adds(&b, ",\"class_name\":");
        buf_json_str(&b, (cls != NULL) ? cls->name : "");
        buf_addf(&b, ",\"recorded\":%d", (sc != NULL) ? 1 : 0);
        if (sc != NULL) {
            buf_addf(&b, ",\"usual\":%.1f,\"exam\":%.1f,\"final_score\":%.1f",
                     sc->usual, sc->exam, sc->final_score);
            buf_addf(&b, ",\"status\":%d", sc->status);
            buf_adds(&b, ",\"status_text\":");
            buf_json_str(&b, score_status_text(sc->status));
        } else {
            buf_adds(&b, ",\"usual\":null,\"exam\":null,\"final_score\":null"
                         ",\"status\":0,\"status_text\":\"\"");
        }
        buf_addc(&b, '}');
    }
    buf_addf(&b, "],\"total\":%lu}", (unsigned long)all.count);
    send_ok_raw(c, b.p);
    buf_free(&b);
    student_list_free(&all);
}

/* POST /api/scores/batch { course_id, rows:[{student_id,usual,exam,status}] } */
static void h_score_batch(Database *db, web_sock_t c, const Request *rq,
                          const Session *ss)
{
    int         course_id = 0;
    const char *arr;
    const char *cur;
    char        obj[512];
    ScoreInput *rows = NULL;
    size_t      cap = 0;
    size_t      n = 0;
    size_t      bad = 0;
    char        err[160];
    int         ins = 0;
    int         upd = 0;
    int         rc;
    Course     *co;
    Status      st;
    Buf         b;

    if (ss->role == ROLE_STUDENT) {
        deny_if_student(c, ss);
        return;
    }
    if (!json_int(rq->body, "course_id", &course_id) || course_id <= 0) {
        send_errorf(c, 400, "INVALID", "请选择课程");
        return;
    }
    co = course_find(db, course_id);
    if (co == NULL) {
        send_errorf(c, 404, "NOT_FOUND", "课程不存在（编号 %d）", course_id);
        return;
    }
    if (ss->role == ROLE_TEACHER && strcmp(co->teacher, ss->username) != 0) {
        send_errorf(c, 403, "FORBIDDEN", "只能管理本人任教课程成绩");
        return;
    }
    arr = json_value_ptr(rq->body, "rows");
    if (arr == NULL || *json_ws(arr) != '[') {
        send_errorf(c, 400, "INVALID", "缺少 rows 数组");
        return;
    }
    cur = json_ws(arr) + 1;

    for (;;) {
        rc = json_array_next(&cur, obj, sizeof obj);
        if (rc == 0) {
            break;
        }
        if (rc < 0) {
            free(rows);
            send_errorf(c, 400, "INVALID", "rows 数组格式错误：每行必须是 JSON 对象");
            return;
        }
        if (n >= cap) {
            size_t      ncap = (cap == 0) ? 16 : cap * 2;
            ScoreInput *tmp = (ScoreInput *)realloc(rows, ncap * sizeof *tmp);

            if (tmp == NULL) {
                free(rows);
                send_errorf(c, 500, "MEMORY", "内存不足，未写入任何成绩");
                return;
            }
            rows = tmp;
            cap = ncap;
        }
        memset(&rows[n], 0, sizeof rows[n]);
        if (!json_int(obj, "student_id", &rows[n].student_id)) {
            free(rows);
            send_errorf(c, 400, "INVALID", "第 %lu 行缺少 student_id",
                        (unsigned long)n + 1);
            return;
        }
        /* 分数缺省按 0；非正常状态本来就不用填 */
        rows[n].usual = 0.0;
        rows[n].exam = 0.0;
        json_double(obj, "usual", &rows[n].usual);
        json_double(obj, "exam", &rows[n].exam);
        rows[n].status = SCORE_NORMAL;
        json_int(obj, "status", &rows[n].status);
        n++;
        if (n > 5000) {
            free(rows);
            send_errorf(c, 413, "INVALID", "单次提交不能超过 5000 行");
            return;
        }
    }

    st = score_batch_apply(db, course_id, rows, n, ss->username,
                           &bad, err, sizeof err, &ins, &upd);
    free(rows);
    if (st != STATUS_OK) {
        if (bad > 0) {
            send_errorf(c, 400, "INVALID", "第 %lu 行：%s（整批未写入）",
                        (unsigned long)bad, err);
        } else {
            send_errorf(c, (st == STATUS_ERR_NOT_FOUND) ? 404 : 400, "INVALID",
                        "%s（整批未写入）", err);
        }
        return;
    }

    if (upd + ins > 0) {
        char detail[TEXT_LEN];

        snprintf(detail, sizeof detail, "%s 新增%d覆盖%d",
                 co->course_no, ins, upd);
        audit_log(db, ss->username, "SCORE_BATCH", detail);
        if (db_save(db) != STATUS_OK) {
            send_errorf(c, 500, "IO", "成绩已写入但保存失败，请检查 data/ 目录权限");
            return;
        }
    }

    buf_init(&b);
    buf_addf(&b, "{\"course_id\":%d,\"inserted\":%d,\"updated\":%d,\"total\":%d}",
             course_id, ins, upd, ins + upd);
    send_ok_raw(c, b.p);
    buf_free(&b);
}

static void h_score_delete(Database *db, web_sock_t c, const Request *rq,
                           const Session *ss)
{
    int     student_id = 0;
    int     course_id = 0;
    Student *stu;
    Score   *sc;

    if (ss->role == ROLE_STUDENT) {
        deny_if_student(c, ss);
        return;
    }
    if (!qparam_int(rq->query, "student_id", &student_id) ||
        !qparam_int(rq->query, "course_id", &course_id)) {
        send_errorf(c, 400, "INVALID", "请提供 student_id 与 course_id");
        return;
    }
    stu = student_find(db, student_id);
    sc = score_find(db, student_id, course_id);
    if (ss->role == ROLE_TEACHER) {
        Course *co = course_find(db, course_id);
        if (co == NULL || strcmp(co->teacher, ss->username) != 0) {
            send_errorf(c, 403, "FORBIDDEN", "只能管理本人任教课程成绩");
            return;
        }
        if (stu == NULL || sc == NULL) {
            send_errorf(c, 403, "FORBIDDEN", "教师只能删除本人课程已有成绩");
            return;
        }
    }
    if (sc == NULL) {
        send_errorf(c, 404, "NOT_FOUND", "该学生这门课还没有成绩记录");
        return;
    }
    if (score_remove(db, student_id, course_id) != STATUS_OK) {
        send_errorf(c, 500, "IO", "删除成绩失败");
        return;
    }
    audit_log(db, ss->username, "SCORE_REMOVE", (stu != NULL) ? stu->student_no : "");
    if (db_save(db) != STATUS_OK) {
        send_errorf(c, 500, "IO", "删除已生效但保存失败，请检查 data/ 目录权限");
        return;
    }
    send_ok_raw(c, "null");
}

/* ---------- 统计 ---------- */

static void h_stats_course(Database *db, web_sock_t c, const char *query,
                           int id, const Session *ss)
{
    Course      *co;
    CourseStats  st;
    Status       rc;
    char         term[TERM_LEN];
    Buf          b;

    if (is_student_role(ss)) {
        deny_if_student(c, ss);
        return;
    }
    co = course_find(db, id);
    if (co == NULL) {
        send_errorf(c, 404, "NOT_FOUND", "课程不存在（编号 %d）", id);
        return;
    }
    memset(term, 0, sizeof term);
    qparam(query, "term", term, sizeof term);
    rc = stats_course(db, id, &st, term);
    if (rc != STATUS_OK) {
        if (term[0] != '\0') {
            send_errorf(c, 404, "NOT_FOUND",
                        "课程「%s」不在 %s，或该学期暂无成绩", co->name, term);
        } else {
            send_errorf(c, 404, "NOT_FOUND", "课程「%s」暂无成绩，无法统计", co->name);
        }
        return;
    }
    buf_init(&b);
    buf_addf(&b, "{\"course_id\":%d,\"course_name\":", id);
    buf_json_str(&b, co->name);
    buf_addf(&b, ",\"count\":%d,\"average\":%.2f,\"highest\":%.1f,\"lowest\":%.1f",
             st.count, st.average, st.highest, st.lowest);
    buf_addf(&b, ",\"pass_rate\":%.4f,\"pass_rate_text\":\"%.2f%%\"",
             st.pass_rate, st.pass_rate * 100.0);
    buf_addf(&b, ",\"distribution\":[%d,%d,%d,%d,%d]",
             st.distribution[0], st.distribution[1], st.distribution[2],
             st.distribution[3], st.distribution[4]);
    buf_adds(&b, ",\"distribution_labels\":[\"<60\",\"60-69\",\"70-79\",\"80-89\",\"90-100\"]}");
    send_ok_raw(c, b.p);
    buf_free(&b);
}

static void h_stats_class(Database *db, web_sock_t c, const char *query,
                          int id, const Session *ss)
{
    ClassStats  st;
    Status      rc;
    const char *name = "全部班级";
    char        term[TERM_LEN];
    Buf         b;

    if (is_student_role(ss)) {
        deny_if_student(c, ss);
        return;
    }
    if (id > 0) {
        Class *cl = cls_find(db, id);

        if (cl == NULL) {
            send_errorf(c, 404, "NOT_FOUND", "班级不存在（编号 %d）", id);
            return;
        }
        name = cl->name;
    }
    memset(term, 0, sizeof term);
    qparam(query, "term", term, sizeof term);
    rc = stats_class(db, id, &st, term);
    if (rc != STATUS_OK) {
        if (term[0] != '\0') {
            send_errorf(c, 404, "NOT_FOUND",
                        "班级「%s」在 %s 暂无成绩，无法统计", name, term);
        } else {
            send_errorf(c, 404, "NOT_FOUND", "班级「%s」暂无成绩，无法统计", name);
        }
        return;
    }
    buf_init(&b);
    buf_addf(&b, "{\"class_id\":%d,\"class_name\":", id);
    buf_json_str(&b, name);
    buf_addf(&b, ",\"count\":%d,\"average\":%.2f,\"highest\":%.1f,\"lowest\":%.1f",
             st.count, st.average, st.highest, st.lowest);
    buf_addf(&b, ",\"pass_rate\":%.4f,\"pass_rate_text\":\"%.2f%%\"",
             st.pass_rate, st.pass_rate * 100.0);
    buf_addf(&b, ",\"distribution\":[%d,%d,%d,%d,%d]",
             st.distribution[0], st.distribution[1], st.distribution[2],
             st.distribution[3], st.distribution[4]);
    buf_adds(&b, ",\"distribution_labels\":[\"<60\",\"60-69\",\"70-79\",\"80-89\",\"90-100\"]}");
    send_ok_raw(c, b.p);
    buf_free(&b);
}

static void h_stats_rank(Database *db, web_sock_t c, const char *query,
                         int class_id, const Session *ss)
{
    StudentRank *arr;
    size_t       cap;
    size_t       count = 0;
    size_t       i;
    Status       rc;
    char         term[TERM_LEN];
    Buf          b;

    if (is_student_role(ss)) {
        deny_if_student(c, ss);
        return;
    }
    if (class_id > 0 && cls_find(db, class_id) == NULL) {
        send_errorf(c, 404, "NOT_FOUND", "班级不存在（编号 %d）", class_id);
        return;
    }
    /* 容量按「该范围内学生数」估，排名只统计有成绩的学生，不会超 */
    {
        StudentList all;

        student_list_init(&all);
        student_list(db, "", class_id, &all);
        cap = all.count;
        student_list_free(&all);
    }
    if (cap == 0) {
        send_ok_raw(c, "{\"items\":[],\"total\":0}");
        return;
    }
    arr = (StudentRank *)xcalloc(cap, sizeof *arr);
    memset(term, 0, sizeof term);
    qparam(query, "term", term, sizeof term);
    rc = stats_class_rank(db, class_id, arr, cap, &count, term);
    if (rc != STATUS_OK) {
        free(arr);
        send_errorf(c, 404, "NOT_FOUND", "该班级暂无成绩，无法排名");
        return;
    }

    buf_init(&b);
    buf_adds(&b, "{\"items\":[");
    for (i = 0; i < count; i++) {
        Student *s = student_find(db, arr[i].student_id);

        if (i > 0) {
            buf_addc(&b, ',');
        }
        buf_addf(&b, "{\"student_id\":%d,\"student_no\":", arr[i].student_id);
        buf_json_str(&b, (s != NULL) ? s->student_no : "");
        buf_adds(&b, ",\"name\":");
        buf_json_str(&b, (s != NULL) ? s->name : "");
        buf_addf(&b, ",\"weighted_average\":%.2f,\"gpa\":%.2f,\"rank\":%d}",
                 arr[i].weighted_average, arr[i].gpa, arr[i].rank);
    }
    buf_addf(&b, "],\"total\":%lu}", (unsigned long)count);
    send_ok_raw(c, b.p);
    buf_free(&b);
    free(arr);
}

static void h_stats_student(Database *db, web_sock_t c, const char *query,
                            int id, const Session *ss)
{
    Student *s;
    double   avg = 0.0;
    double   gpa = 0.0;
    Status   rc;
    char     term[TERM_LEN];
    Buf      b;

    if (ss->role != ROLE_ADMIN && (ss->role != ROLE_STUDENT || ss->ref_id != id)) {
        send_errorf(c, 403, "FORBIDDEN", "当前账号只能查看本人统计");
        return;
    }
    s = student_find(db, id);
    if (s == NULL) {
        send_errorf(c, 404, "NOT_FOUND", "学生不存在（编号 %d）", id);
        return;
    }
    memset(term, 0, sizeof term);
    qparam(query, "term", term, sizeof term);
    rc = stats_student_gpa(db, id, &avg, &gpa, term);
    if (rc != STATUS_OK) {
        send_errorf(c, 404, "NOT_FOUND", "学生「%s」暂无成绩，无法计算 GPA", s->name);
        return;
    }
    buf_init(&b);
    buf_addf(&b, "{\"student_id\":%d,\"student_no\":", id);
    buf_json_str(&b, s->student_no);
    buf_adds(&b, ",\"name\":");
    buf_json_str(&b, s->name);
    buf_addf(&b, ",\"weighted_average\":%.2f,\"gpa\":%.2f}", avg, gpa);
    send_ok_raw(c, b.p);
    buf_free(&b);
}

/* ---------- 教师工作台（只读） ---------- */

static void h_teacher_overview(Database *db, web_sock_t c, const Session *ss)
{
    size_t i;
    size_t j;
    size_t total_courses = 0;
    size_t total_scores = 0;
    Buf    b;

    if (ss->role != ROLE_TEACHER) {
        send_errorf(c, 403, "FORBIDDEN", "教师工作台仅限教师账号访问");
        return;
    }
    buf_init(&b);
    buf_adds(&b, "{\"teacher\":");
    buf_json_str(&b, ss->username);
    buf_adds(&b, ",\"courses\":[");
    for (i = 0; i < db->courses.count; i++) {
        Course      *co = &db->courses.items[i];
        CourseStats st;
        Status      stat_rc;
        ScoreList   scores;

        if (co->teacher[0] == '\0' ||
            strcmp(co->teacher, ss->username) != 0) {
            continue;
        }
        if (total_courses > 0) {
            buf_addc(&b, ',');
        }
        total_courses++;
        buf_adds(&b, "{\"course\":");
        json_course(&b, co);
        stat_rc = stats_course(db, co->id, &st, NULL);
        if (stat_rc == STATUS_OK) {
            buf_addf(&b, ",\"stats\":{\"count\":%d,\"average\":%.2f,"
                         "\"highest\":%.1f,\"lowest\":%.1f",
                     st.count, st.average, st.highest, st.lowest);
            buf_addf(&b, ",\"pass_rate\":%.4f,\"pass_rate_text\":\"%.2f%%\"",
                     st.pass_rate, st.pass_rate * 100.0);
            buf_addf(&b, ",\"distribution\":[%d,%d,%d,%d,%d]",
                     st.distribution[0], st.distribution[1], st.distribution[2],
                     st.distribution[3], st.distribution[4]);
            buf_adds(&b, ",\"distribution_labels\":[\"<60\",\"60-69\","
                         "\"70-79\",\"80-89\",\"90-100\"]}");
        } else {
            buf_adds(&b, ",\"stats\":null");
        }
        score_list_init(&scores);
        buf_adds(&b, ",\"scores\":[");
        if (score_list_course(db, co->id, &scores) == STATUS_OK) {
            qsort(scores.items, scores.count, sizeof scores.items[0],
                  cmp_score_final_desc);
            for (j = 0; j < scores.count; j++) {
                if (j > 0) {
                    buf_addc(&b, ',');
                }
                json_score(&b, db, &scores.items[j]);
            }
            total_scores += scores.count;
        }
        buf_adds(&b, "]}");
        score_list_free(&scores);
    }
    buf_addf(&b, "],\"total_courses\":%lu,\"total_scores\":%lu}",
             (unsigned long)total_courses, (unsigned long)total_scores);
    send_ok_raw(c, b.p);
    buf_free(&b);
}

/* ---------- 导出 ---------- */

static void h_export(Database *db, web_sock_t c, int kind, int id,
                     const char *query, const Session *ss)
{
    char    name[128];
    char    raw_name[128];
    char    term[TERM_LEN];
    char    path[PATH_LEN];
    char    action[24];
    char    detail[TEXT_LEN];
    Status  st;
    Buf     b;

    if (is_student_role(ss)) {
        deny_if_student(c, ss);
        return;
    }
    memset(term, 0, sizeof term);
    qparam(query, "term", term, sizeof term);

    if (kind == 0) {                       /* 学生成绩单 */
        Student *s = student_find(db, id);

        if (s == NULL) {
            send_errorf(c, 404, "NOT_FOUND", "学生不存在（编号 %d）", id);
            return;
        }
        snprintf(raw_name, sizeof raw_name, "report_%s.html", s->student_no);
        export_name_with_term(raw_name, term, name, sizeof name);
        db_data_path(db, name, path, sizeof path);
        st = export_student_report(db, id, path, term);
        safe_strcpy(action, sizeof action, "EXPORT_REPORT");
        safe_strcpy(detail, sizeof detail, s->student_no);
    } else if (kind == 1) {                /* 课程成绩 CSV */
        Course *co = course_find(db, id);

        if (co == NULL) {
            send_errorf(c, 404, "NOT_FOUND", "课程不存在（编号 %d）", id);
            return;
        }
        snprintf(raw_name, sizeof raw_name, "course_%s.csv", co->course_no);
        export_name_with_term(raw_name, term, name, sizeof name);
        db_data_path(db, name, path, sizeof path);
        st = export_course_csv(db, id, path, term);
        safe_strcpy(action, sizeof action, "EXPORT_CSV");
        safe_strcpy(detail, sizeof detail, co->course_no);
    } else {                               /* 班级排名 HTML */
        Class *cl = cls_find(db, id);

        if (cl == NULL) {
            send_errorf(c, 404, "NOT_FOUND", "班级不存在（编号 %d）", id);
            return;
        }
        snprintf(raw_name, sizeof raw_name, "class_%d.html", id);
        export_name_with_term(raw_name, term, name, sizeof name);
        db_data_path(db, name, path, sizeof path);
        st = export_class_rank_html(db, id, path, term);
        safe_strcpy(action, sizeof action, "EXPORT_RANK");
        safe_strcpy(detail, sizeof detail, cl->name);
    }

    if (st != STATUS_OK) {
        if (st == STATUS_ERR_NOT_FOUND) {
            send_errorf(c, 404, "NOT_FOUND", "没有可导出的数据：该范围内还没有成绩记录");
        } else {
            send_status_error(c, st, "导出失败：无法写入 data/ 目录，请检查权限");
        }
        return;
    }
    audit_log(db, ss->username, action, detail);

    buf_init(&b);
    buf_adds(&b, "{\"filename\":");
    buf_json_str(&b, name);
    buf_adds(&b, ",\"url\":\"/exports/");
    buf_adds(&b, name);
    buf_adds(&b, "\"}");
    send_ok_raw(c, b.p);
    buf_free(&b);
}

/* ---------- 日志 ---------- */

typedef struct {
    char time[32];
    char actor[64];
    char action[32];
    char detail[256];
} LogRec;

/* 解析一行 audit.log：[时间] 操作者 | 动作 | 详情 */
static void log_parse(const char *line, LogRec *r)
{
    const char *p1 = NULL;
    const char *p2;

    memset(r, 0, sizeof *r);
    if (line[0] == '[') {
        p1 = strchr(line, ']');
        if (p1 != NULL) {
            size_t len = (size_t)(p1 - line - 1);

            if (len >= sizeof r->time) {
                len = sizeof r->time - 1;
            }
            memcpy(r->time, line + 1, len);
            r->time[len] = '\0';
            p1++;
        }
    }
    if (p1 == NULL) {
        p1 = line;
    }
    p2 = strchr(p1, '|');
    if (p2 == NULL) {
        safe_strcpy(r->detail, sizeof r->detail, p1);
        return;
    }
    {
        const char *s = p1;
        size_t      len;

        while (*s == ' ') {
            s++;
        }
        len = (size_t)(p2 - s);
        while (len > 0 && s[len - 1] == ' ') {
            len--;
        }
        if (len >= sizeof r->actor) {
            len = sizeof r->actor - 1;
        }
        memcpy(r->actor, s, len);
    }
    p1 = strchr(p2 + 1, '|');
    if (p1 == NULL) {
        safe_strcpy(r->action, sizeof r->action, p2 + 1);
        return;
    }
    {
        const char *s = p2 + 1;
        size_t      len;

        while (*s == ' ') {
            s++;
        }
        len = (size_t)(p1 - s);
        while (len > 0 && s[len - 1] == ' ') {
            len--;
        }
        if (len >= sizeof r->action) {
            len = sizeof r->action - 1;
        }
        memcpy(r->action, s, len);
        s = p1 + 1;
        while (*s == ' ') {
            s++;
        }
        safe_strcpy(r->detail, sizeof r->detail, s);
    }
}

/* 按条件读取日志，返回条数；调用方负责 free(*out) */
static size_t load_logs(Database *db, const char *action, const char *actor,
                        const char *from, const char *to, LogRec **out)
{
    char   path[PATH_LEN];
    char   line[WEB_LOG_WIDTH];
    FILE  *fp;
    LogRec *arr = NULL;
    size_t cap = 0;
    size_t n = 0;

    *out = NULL;
    db_data_path(db, "audit.log", path, sizeof path);
    fp = fopen(path, "r");
    if (fp == NULL) {
        return 0;
    }
    while (fgets(line, sizeof line, fp) != NULL) {
        LogRec r;
        char  *nl;

        nl = strchr(line, '\n');
        if (nl != NULL) {
            *nl = '\0';
        }
        if (line[0] == '\0') {
            continue;
        }
        log_parse(line, &r);
        if (action != NULL && action[0] != '\0' && strcmp(r.action, action) != 0) {
            continue;
        }
        if (actor != NULL && actor[0] != '\0' && strstr(r.actor, actor) == NULL) {
            continue;
        }
        /* 时间形如 2026-12-11 18:00:00，按前 10 位日期比较即可 */
        if (from != NULL && from[0] != '\0' && strncmp(r.time, from, 10) < 0) {
            continue;
        }
        if (to != NULL && to[0] != '\0' && strncmp(r.time, to, 10) > 0) {
            continue;
        }
        if (n >= cap) {
            size_t  ncap = (cap == 0) ? 128 : cap * 2;
            LogRec *tmp = (LogRec *)realloc(arr, ncap * sizeof *tmp);

            if (tmp == NULL) {
                free(arr);
                fclose(fp);
                return 0;
            }
            arr = tmp;
            cap = ncap;
        }
        arr[n++] = r;
    }
    fclose(fp);
    *out = arr;
    return n;
}

/* GET /api/logs?page=&page_size=&action=&actor=&from=&to=（FR-27） */
static void h_logs(Database *db, web_sock_t c, const Request *rq,
                   const Session *ss)
{
    char    action[32];
    char    actor[64];
    char    from[16];
    char    to[16];
    int     page = 1;
    int     page_size = 20;
    LogRec *items = NULL;
    size_t  total;
    size_t  start;
    size_t  end;
    size_t  i;
    Buf     b;

    if (is_student_role(ss)) {
        deny_if_student(c, ss);
        return;
    }
    memset(action, 0, sizeof action);
    memset(actor, 0, sizeof actor);
    memset(from, 0, sizeof from);
    memset(to, 0, sizeof to);
    qparam(rq->query, "action", action, sizeof action);
    qparam(rq->query, "actor", actor, sizeof actor);
    qparam(rq->query, "from", from, sizeof from);
    qparam(rq->query, "to", to, sizeof to);
    qparam_int(rq->query, "page", &page);
    if (!qparam_int(rq->query, "page_size", &page_size) || page_size < 1) {
        page_size = 20;
    }
    if (page_size > 500) {
        page_size = 500;
    }

    total = load_logs(db, action, actor, from, to, &items);

    /* 最新的在前：第 1 页显示最后 20 条 */
    page_window(total, page, page_size, &start, &end, &page);
    buf_init(&b);
    buf_adds(&b, "{\"items\":[");
    for (i = start; i < end; i++) {
        const LogRec *r = &items[total - 1 - i];

        if (i > start) {
            buf_addc(&b, ',');
        }
        buf_adds(&b, "{\"time\":");
        buf_json_str(&b, r->time);
        buf_adds(&b, ",\"actor\":");
        buf_json_str(&b, r->actor);
        buf_adds(&b, ",\"action\":");
        buf_json_str(&b, r->action);
        buf_adds(&b, ",\"detail\":");
        buf_json_str(&b, r->detail);
        buf_addc(&b, '}');
    }
    buf_addf(&b, "],\"total\":%lu,\"page\":%d,\"page_size\":%d}",
             (unsigned long)total, page, page_size);
    send_ok_raw(c, b.p);
    buf_free(&b);
    free(items);
}

/* 导出用：字段里的逗号/换行换成空格，避免列数错位 */
static void csv_sanitize(const char *src, char *dst, size_t cap)
{
    size_t o = 0;

    while (*src != '\0' && o + 1 < cap) {
        char ch = *src++;

        if (ch == ',' || ch == '\r' || ch == '\n') {
            ch = ' ';
        } else if (ch == '"') {
            ch = '\'';
        }
        dst[o++] = ch;
    }
    dst[o] = '\0';
}

/* GET /api/logs/export?同筛选条件：导出 CSV（带 BOM，Excel 不乱码） */
static void h_logs_export(Database *db, web_sock_t c, const Request *rq,
                          const Session *ss)
{
    char    action[32];
    char    actor[64];
    char    from[16];
    char    to[16];
    LogRec *items = NULL;
    size_t  total;
    size_t  i;
    Buf     b;

    if (is_student_role(ss)) {
        deny_if_student(c, ss);
        return;
    }
    memset(action, 0, sizeof action);
    memset(actor, 0, sizeof actor);
    memset(from, 0, sizeof from);
    memset(to, 0, sizeof to);
    qparam(rq->query, "action", action, sizeof action);
    qparam(rq->query, "actor", actor, sizeof actor);
    qparam(rq->query, "from", from, sizeof from);
    qparam(rq->query, "to", to, sizeof to);

    total = load_logs(db, action, actor, from, to, &items);

    buf_init(&b);
    buf_adds(&b, "\xEF\xBB\xBF");
    buf_adds(&b, "time,actor,action,detail\r\n");
    for (i = 0; i < total; i++) {
        char t[64];
        char a[96];
        char act[48];
        char d[300];

        csv_sanitize(items[i].time, t, sizeof t);
        csv_sanitize(items[i].actor, a, sizeof a);
        csv_sanitize(items[i].action, act, sizeof act);
        csv_sanitize(items[i].detail, d, sizeof d);
        buf_addf(&b, "%s,%s,%s,%s\r\n", t, a, act, d);
    }
    send_response(c, 200, WEB_CT_CSV, b.p, b.len);
    buf_free(&b);
    free(items);
}

/* ============================================================
 * 十三点五、批量导入（预检 + 提交两阶段）
 *
 * 设计要点（对应 docs/06-数据导入设计.md）：
 *   1. 预检不改内存，只回答「这一批能不能进、会怎么进」，前端拿它做进度与错误清单；
 *   2. 提交时再校验一遍，杜绝前端伪造或两次请求之间数据被改；
 *   3. 只要有任意一行不通过，整批拒绝，不做部分导入——这是「要么全进、要么全不进」的简单保证；
 *   4. 写盘失败才需要真回滚：提交前先 db_save 一次，此时 .bak 就是导入前状态，
 *      失败时用 .bak 覆盖回去再 db_open 重载，不需要额外的事务日志。
 * ============================================================ */

#define IMPORT_ROW_MAX   5000
#define IMPORT_ERR_MAX   50
#define IMPORT_OBJ_MAX   8192

typedef struct {
    char entity[16];
    char strategy[16];
    int  total;
    int  bad;          /* 校验不通过的行数 */
    int  dup;          /* 命中重复的行数 */
    int  ins;
    int  upd;
    int  skip;
    int  err_shown;
    Buf  errs;         /* 错误明细 JSON 片段 */
} ImportCtx;

/* 取 key 对应值的起始指针，不拷贝；用于遍历数组 */
static const char *json_value_ptr(const char *json, const char *key)
{
    const char *p;

    if (json == NULL || key == NULL) {
        return NULL;
    }
    p = json_ws(json);
    if (*p != '{') {
        return NULL;
    }
    p++;
    for (;;) {
        const char *ks;
        const char *ke;
        size_t      klen;

        p = json_ws(p);
        if (*p != '"') {
            return NULL;
        }
        ks = p + 1;
        p = json_skip_string(p);
        if (p == NULL) {
            return NULL;
        }
        ke = p - 1;
        klen = (size_t)(ke - ks);
        p = json_ws(p);
        if (*p != ':') {
            return NULL;
        }
        p = json_ws(p + 1);
        if (klen == strlen(key) && strncmp(ks, key, klen) == 0) {
            return p;
        }
        p = json_skip_value(p);
        if (p == NULL) {
            return NULL;
        }
        p = json_ws(p);
        if (*p == ',') {
            p++;
            continue;
        }
        return NULL;
    }
}

/* 依次取出数组里的对象文本：1 取到，0 结束，-1 格式错误 */
static int json_array_next(const char **cur, char *buf, size_t cap)
{
    const char *p = json_ws(*cur);
    const char *start;
    size_t      n;
    int         depth = 0;

    if (*p == ']' || *p == '\0') {
        return 0;
    }
    if (*p != '{') {
        return -1;
    }
    start = p;
    while (*p != '\0') {
        if (*p == '"') {
            p = json_skip_string(p);
            if (p == NULL) {
                return -1;
            }
            continue;
        }
        if (*p == '{' || *p == '[') {
            depth++;
        } else if (*p == '}' || *p == ']') {
            depth--;
            if (depth == 0) {
                p++;
                break;
            }
        }
        p++;
    }
    n = (size_t)(p - start);
    if (n >= cap) {
        return -1;
    }
    memcpy(buf, start, n);
    buf[n] = '\0';
    p = json_ws(p);
    if (*p == ',') {
        p++;
    }
    *cur = p;
    return 1;
}

static void import_err(ImportCtx *ctx, int row, const char *field, const char *msg)
{
    ctx->bad++;
    if (ctx->err_shown >= IMPORT_ERR_MAX) {
        return;                            /* 明细只留前 50 条，总数照样统计 */
    }
    ctx->err_shown++;
    if (ctx->errs.len > 0) {
        buf_addc(&ctx->errs, ',');
    }
    buf_adds(&ctx->errs, "{\"row\":");
    buf_addf(&ctx->errs, "%d", row);
    buf_adds(&ctx->errs, ",\"field\":");
    buf_json_str(&ctx->errs, field);
    buf_adds(&ctx->errs, ",\"message\":");
    buf_json_str(&ctx->errs, msg);
    buf_addc(&ctx->errs, '}');
}

/* 一行学生数据：返回 1 新增 / 2 更新 / 3 跳过 / 0 不合法 */
static int import_student_row(Database *db, const char *obj, int row,
                              int commit, ImportCtx *ctx)
{
    Student  s;
    Student *exist;
    Buf      err;
    char     cname[NAME_LEN];

    memset(&s, 0, sizeof s);
    s.active = 1;
    s.enroll_year = 2026;

    /* 表格里写的通常是班级名而不是 id，先解析一次 */
    if (json_string(obj, "class_name", cname, sizeof cname) && !is_blank(cname)) {
        Class *cl = cls_find_name(db, cname);

        if (cl == NULL) {
            char msg[160];

            snprintf(msg, sizeof msg, "班级「%s」不存在，请先在班级管理里创建该班级", cname);
            import_err(ctx, row, "班级", msg);
            return 0;
        }
        s.class_id = cl->id;
    }

    buf_init(&err);
    if (!fill_student(db, obj, &s, &err)) {
        import_err(ctx, row, "字段", (err.p != NULL) ? err.p : "字段不合法");
        buf_free(&err);
        return 0;
    }
    buf_free(&err);

    exist = student_find_no(db, s.student_no);
    if (exist != NULL) {
        if (strcmp(ctx->strategy, "abort") == 0) {
            char msg[160];

            snprintf(msg, sizeof msg, "学号「%s」已存在，按「遇重复即中止」停止", s.student_no);
            import_err(ctx, row, "学号", msg);
            return 0;
        }
        ctx->dup++;
        if (strcmp(ctx->strategy, "skip") == 0) {
            ctx->skip++;
            return 3;
        }
        ctx->upd++;
        if (commit) {
            s.id = exist->id;
            if (student_update(db, &s) != STATUS_OK) {
                import_err(ctx, row, "学号", "更新失败：数据与服务端校验冲突");
                return 0;
            }
        }
        return 2;
    }

    ctx->ins++;
    if (commit && student_add(db, &s) != STATUS_OK) {
        import_err(ctx, row, "学号", "新增失败：数据不合法或内存不足");
        return 0;
    }
    return 1;
}

/* 一行课程数据（FR-31）：返回 1 新增 / 2 覆盖 / 3 跳过 / 0 不合法 */
static int import_course_row(Database *db, const char *obj, int row,
                             int commit, ImportCtx *ctx)
{
    Course  c;
    Course *exist;
    char    msg[160];

    memset(&c, 0, sizeof c);
    c.credit = 0.0;
    c.hours = 0;
    c.category = CATEGORY_REQUIRED;
    if (!json_string(obj, "course_no", c.course_no, sizeof c.course_no) ||
        is_blank(c.course_no)) {
        import_err(ctx, row, "课程号", "缺少课程号");
        return 0;
    }
    if (!json_string(obj, "name", c.name, sizeof c.name) || is_blank(c.name)) {
        import_err(ctx, row, "课程名", "缺少课程名");
        return 0;
    }
    if (!json_double(obj, "credit", &c.credit)) {
        import_err(ctx, row, "学分", "学分缺失或不是数字");
        return 0;
    }
    json_int(obj, "hours", &c.hours);
    json_string(obj, "term", c.term, sizeof c.term);
    json_string(obj, "teacher", c.teacher, sizeof c.teacher);
    json_int(obj, "category", &c.category);

    exist = course_find_no(db, c.course_no);
    if (exist != NULL) {
        if (strcmp(ctx->strategy, "abort") == 0) {
            snprintf(msg, sizeof msg, "课程号「%s」已存在，按「遇重复即中止」停止",
                     c.course_no);
            import_err(ctx, row, "课程号", msg);
            return 0;
        }
        ctx->dup++;
        if (strcmp(ctx->strategy, "skip") == 0) {
            ctx->skip++;
            return 3;
        }
        ctx->upd++;
        if (commit) {
            c.id = exist->id;
            if (course_update(db, &c) != STATUS_OK) {
                import_err(ctx, row, "课程号", "更新失败：数据与服务端校验冲突");
                return 0;
            }
        }
        return 2;
    }

    ctx->ins++;
    if (commit && course_add(db, &c) != STATUS_OK) {
        import_err(ctx, row, "课程号", "新增失败：数据不合法或内存不足");
        return 0;
    }
    return 1;
}

/* 一行班级数据（FR-31）：按班级名判重 */
static int import_class_row(Database *db, const char *obj, int row,
                            int commit, ImportCtx *ctx)
{
    Class  c;
    Class *exist;
    char   msg[160];

    memset(&c, 0, sizeof c);
    c.grade_year = 2026;
    if (!json_string(obj, "name", c.name, sizeof c.name) || is_blank(c.name)) {
        import_err(ctx, row, "班级名", "缺少班级名");
        return 0;
    }
    json_string(obj, "major", c.major, sizeof c.major);
    json_int(obj, "grade_year", &c.grade_year);
    json_string(obj, "advisor", c.advisor, sizeof c.advisor);

    exist = cls_find_name(db, c.name);
    if (exist != NULL) {
        if (strcmp(ctx->strategy, "abort") == 0) {
            snprintf(msg, sizeof msg, "班级「%s」已存在，按「遇重复即中止」停止", c.name);
            import_err(ctx, row, "班级名", msg);
            return 0;
        }
        ctx->dup++;
        if (strcmp(ctx->strategy, "skip") == 0) {
            ctx->skip++;
            return 3;
        }
        ctx->upd++;
        if (commit) {
            c.id = exist->id;
            if (cls_update(db, &c) != STATUS_OK) {
                import_err(ctx, row, "班级名", "更新失败：数据与服务端校验冲突");
                return 0;
            }
        }
        return 2;
    }

    ctx->ins++;
    if (commit && cls_add(db, &c) != STATUS_OK) {
        import_err(ctx, row, "班级名", "新增失败：数据不合法或内存不足");
        return 0;
    }
    return 1;
}

/* 一行成绩数据：返回 1 新增 / 2 覆盖 / 3 跳过 / 0 不合法 */
static int import_score_row(Database *db, const char *obj, int row,
                            int commit, ImportCtx *ctx)
{
    char     sno[CODE_LEN];
    char     cno[CODE_LEN];
    int      status = SCORE_NORMAL;
    double   usual = 0.0;
    double   exam = 0.0;
    Student *stu;
    Course  *co;
    Score   *exist;
    char     msg[160];

    if (!json_string(obj, "student_no", sno, sizeof sno) || is_blank(sno)) {
        import_err(ctx, row, "学号", "缺少学号");
        return 0;
    }
    if (!json_string(obj, "course_no", cno, sizeof cno) || is_blank(cno)) {
        import_err(ctx, row, "课程号", "缺少课程号");
        return 0;
    }
    stu = student_find_no(db, sno);
    if (stu == NULL) {
        snprintf(msg, sizeof msg, "学号「%s」不存在，请先导入或新增该学生", sno);
        import_err(ctx, row, "学号", msg);
        return 0;
    }
    co = course_find_no(db, cno);
    if (co == NULL) {
        snprintf(msg, sizeof msg, "课程号「%s」不存在，请先在课程管理里创建", cno);
        import_err(ctx, row, "课程号", msg);
        return 0;
    }
    /* 可选状态列（FR-25）：不给就按「正常」 */
    if (json_int(obj, "status", &status) && !score_status_valid(status)) {
        import_err(ctx, row, "状态",
                   "状态只能是 0 正常 / 1 缺考 / 2 缓考 / 3 免修 / 4 违纪");
        return 0;
    }
    if (status == SCORE_NORMAL) {
        if (!json_double(obj, "usual", &usual)) {
            import_err(ctx, row, "平时分", "平时分缺失或不是数字");
            return 0;
        }
        if (!json_double(obj, "exam", &exam)) {
            import_err(ctx, row, "期末分", "期末分缺失或不是数字");
            return 0;
        }
        if (score_validate(usual, exam) != STATUS_OK) {
            snprintf(msg, sizeof msg, "分数超出 0–100：平时 %.1f / 期末 %.1f",
                     usual, exam);
            import_err(ctx, row, "分数", msg);
            return 0;
        }
    }

    exist = score_find(db, stu->id, co->id);
    if (exist != NULL) {
        if (strcmp(ctx->strategy, "abort") == 0) {
            import_err(ctx, row, "成绩", "该学生这门课已有成绩，按「遇重复即中止」停止");
            return 0;
        }
        ctx->dup++;
        if (strcmp(ctx->strategy, "skip") == 0) {
            ctx->skip++;
            return 3;
        }
        ctx->upd++;
        if (commit && score_set_full(db, stu->id, co->id, usual, exam, status, NULL, 1)
                != STATUS_OK) {
            import_err(ctx, row, "成绩", "覆盖已有成绩失败");
            return 0;
        }
        return 2;
    }

    ctx->ins++;
    if (commit && score_set_full(db, stu->id, co->id, usual, exam, status, NULL, 1)
        != STATUS_OK) {
        import_err(ctx, row, "成绩", "写入成绩失败");
        return 0;
    }
    return 1;
}

static int copy_file(const char *src, const char *dst)
{
    FILE  *in;
    FILE  *out;
    char   block[4096];
    size_t n;
    int    ok = 1;

    in = fopen(src, "rb");
    if (in == NULL) {
        return 0;
    }
    out = fopen(dst, "wb");
    if (out == NULL) {
        fclose(in);
        return 0;
    }
    while ((n = fread(block, 1, sizeof block, in)) > 0) {
        if (fwrite(block, 1, n, out) != n) {
            ok = 0;
            break;
        }
    }
    fclose(in);
    fclose(out);
    return ok;
}

/* 用 .bak 覆盖回五张表并重新加载；返回 1 表示全部恢复成功 */
static int restore_from_bak(Database *db)
{
    static const char *names[5] = {
        "classes.tsv", "students.tsv", "courses.tsv", "scores.tsv", "users.tsv"
    };
    char   dir[PATH_LEN];
    char   dst[PATH_LEN];
    char   src[PATH_LEN + 8];
    size_t i;
    int    ok = 1;

    safe_strcpy(dir, sizeof dir, db->data_dir);
    for (i = 0; i < 5; i++) {
        db_data_path(db, names[i], dst, sizeof dst);
        snprintf(src, sizeof src, "%s.bak", dst);
        if (!copy_file(src, dst)) {
            ok = 0;
        }
    }
    db_close(db);
    if (db_open(db, dir) != STATUS_OK) {
        ok = 0;
    }
    return ok;
}

static void h_import(Database *db, web_sock_t c, const Request *rq,
                     const Session *ss, int commit)
{
    ImportCtx   ctx;
    const char *rows;
    const char *cur;
    char       *obj;
    int         rc;
    Buf         b;
    char        msg[160];

    if (is_student_role(ss)) {
        deny_if_student(c, ss);
        return;
    }

    memset(&ctx, 0, sizeof ctx);
    buf_init(&ctx.errs);

    if (!json_string(rq->body, "entity", ctx.entity, sizeof ctx.entity)) {
        send_error(c, 400, "INVALID", "缺少 entity 参数（students 或 scores）");
        return;
    }
    if (strcmp(ctx.entity, "students") != 0 && strcmp(ctx.entity, "scores") != 0 &&
        strcmp(ctx.entity, "courses") != 0 && strcmp(ctx.entity, "classes") != 0) {
        send_error(c, 400, "INVALID",
                   "只支持导入 students / scores / courses / classes");
        return;
    }
    if (!json_string(rq->body, "strategy", ctx.strategy, sizeof ctx.strategy)) {
        safe_strcpy(ctx.strategy, sizeof ctx.strategy, "skip");
    }
    if (strcmp(ctx.strategy, "skip") != 0 && strcmp(ctx.strategy, "update") != 0 &&
        strcmp(ctx.strategy, "abort") != 0) {
        send_error(c, 400, "INVALID", "strategy 只能是 skip / update / abort");
        return;
    }

    rows = json_value_ptr(rq->body, "rows");
    if (rows == NULL || *json_ws(rows) != '[') {
        send_error(c, 400, "INVALID", "缺少 rows 数组");
        return;
    }
    cur = json_ws(rows) + 1;

    /* 提交前先落一次盘，让 .bak 成为「导入前状态」 */
    if (commit && db_save(db) != STATUS_OK) {
        buf_free(&ctx.errs);
        send_error(c, 500, "IO", "导入前备份失败，未做任何修改：请检查 data/ 目录权限");
        return;
    }

    obj = (char *)xmalloc(IMPORT_OBJ_MAX);
    for (;;) {
        rc = json_array_next(&cur, obj, IMPORT_OBJ_MAX);
        if (rc == 0) {
            break;
        }
        if (rc < 0) {
            free(obj);
            buf_free(&ctx.errs);
            send_error(c, 400, "INVALID", "rows 数组格式错误：每行必须是 JSON 对象");
            return;
        }
        ctx.total++;
        if (ctx.total > IMPORT_ROW_MAX) {
            free(obj);
            buf_free(&ctx.errs);
            send_error(c, 413, "INVALID", "单次导入不能超过 5000 行，请拆分文件");
            return;
        }
        {
            int rowno = ctx.total;

            json_int(obj, "row", &rowno);
            if (strcmp(ctx.entity, "students") == 0) {
                import_student_row(db, obj, rowno, commit, &ctx);
            } else if (strcmp(ctx.entity, "courses") == 0) {
                import_course_row(db, obj, rowno, commit, &ctx);
            } else if (strcmp(ctx.entity, "classes") == 0) {
                import_class_row(db, obj, rowno, commit, &ctx);
            } else {
                import_score_row(db, obj, rowno, commit, &ctx);
            }
        }
    }
    free(obj);

    buf_init(&b);

    if (ctx.bad > 0) {
        /* 有任意一行不通过就整批取消，保证「要么全进、要么全不进」 */
        snprintf(msg, sizeof msg, "共 %d 行未通过校验，整批已取消，没有写入任何数据",
                 ctx.bad);
        if (commit) {
            buf_adds(&b, "{\"ok\":false,\"error\":{\"code\":\"INVALID\",\"message\":");
            buf_json_str(&b, msg);
            buf_adds(&b, ",\"errors\":[");
            buf_adds(&b, (ctx.errs.p != NULL) ? ctx.errs.p : "");
            buf_addf(&b, "],\"error_total\":%d}}", ctx.bad);
            send_json_raw(c, 400, b.p);
        } else {
            buf_adds(&b, "{\"entity\":");
            buf_json_str(&b, ctx.entity);
            buf_addf(&b, ",\"committed\":false,\"total\":%d,\"invalid\":%d",
                     ctx.total, ctx.bad);
            buf_addf(&b, ",\"duplicate\":%d,\"inserted\":0,\"updated\":0,\"skipped\":0",
                     ctx.dup);
            buf_adds(&b, ",\"errors\":[");
            buf_adds(&b, (ctx.errs.p != NULL) ? ctx.errs.p : "");
            buf_addf(&b, "],\"error_total\":%d}", ctx.bad);
            send_ok_raw(c, b.p);
        }
        buf_free(&b);
        buf_free(&ctx.errs);
        return;
    }

    if (commit) {
        auth_seed_defaults(db);            /* FR-20：补齐导入后新增学生的登录账号（逐人查缺，幂等） */
        if (db_save(db) != STATUS_OK) {
            int restored = restore_from_bak(db);

            buf_free(&b);
            buf_free(&ctx.errs);
            if (restored) {
                send_error(c, 500, "IO",
                           "写盘失败，已回滚到导入前状态（数据未被修改）。请检查 data/ 目录权限或磁盘空间");
            } else {
                send_error(c, 500, "IO",
                           "写盘失败且回滚未完全成功，请从 data/*.bak 手动恢复");
            }
            return;
        }
        audit_log(db, ss->username, "IMPORT",
                  (strcmp(ctx.entity, "students") == 0) ? "学生" : "成绩");
    }

    buf_adds(&b, "{\"entity\":");
    buf_json_str(&b, ctx.entity);
    buf_adds(&b, ",\"strategy\":");
    buf_json_str(&b, ctx.strategy);
    buf_addf(&b, ",\"committed\":%s", commit ? "true" : "false");
    buf_addf(&b, ",\"total\":%d,\"invalid\":0,\"duplicate\":%d", ctx.total, ctx.dup);
    buf_addf(&b, ",\"inserted\":%d,\"updated\":%d,\"skipped\":%d",
             ctx.ins, ctx.upd, ctx.skip);
    buf_adds(&b, ",\"errors\":[],\"error_total\":0}");
    send_ok_raw(c, b.p);
    buf_free(&b);
    buf_free(&ctx.errs);
}

/* ============================================================
 * 十四、排序比较函数
 * ============================================================ */

static int cmp_student_no(const void *a, const void *b)
{
    const Student *x = (const Student *)a;
    const Student *y = (const Student *)b;

    return strcmp(x->student_no, y->student_no);
}

static int cmp_student_name(const void *a, const void *b)
{
    const Student *x = (const Student *)a;
    const Student *y = (const Student *)b;

    return strcmp(x->name, y->name);
}

static int cmp_student_class(const void *a, const void *b)
{
    const Student *x = (const Student *)a;
    const Student *y = (const Student *)b;

    if (x->class_id != y->class_id) {
        return (x->class_id < y->class_id) ? -1 : 1;
    }
    return strcmp(x->student_no, y->student_no);
}

static int cmp_class_name(const void *a, const void *b)
{
    const Class *x = (const Class *)a;
    const Class *y = (const Class *)b;

    return strcmp(x->name, y->name);
}

static int cmp_course_no(const void *a, const void *b)
{
    const Course *x = (const Course *)a;
    const Course *y = (const Course *)b;

    return strcmp(x->course_no, y->course_no);
}

static int cmp_course_name(const void *a, const void *b)
{
    const Course *x = (const Course *)a;
    const Course *y = (const Course *)b;

    return strcmp(x->name, y->name);
}

static int cmp_course_credit(const void *a, const void *b)
{
    const Course *x = (const Course *)a;
    const Course *y = (const Course *)b;

    if (x->credit > y->credit) {
        return -1;
    }
    if (x->credit < y->credit) {
        return 1;
    }
    return strcmp(x->course_no, y->course_no);
}

static int cmp_score_final_desc(const void *a, const void *b)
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

static int cmp_score_course_no(const void *a, const void *b)
{
    const Score *x = (const Score *)a;
    const Score *y = (const Score *)b;

    return (x->course_id < y->course_id) ? -1 : (x->course_id > y->course_id);
}

/* ============================================================
 * 十五、路由
 * ============================================================ */

/* 匹配 base 或 base/<id>；id 缺省为 0。返回 1 匹配 */
static int path_id(const char *path, const char *base, int *id)
{
    size_t n = strlen(base);

    if (strncmp(path, base, n) != 0) {
        return 0;
    }
    if (path[n] == '\0') {
        *id = 0;
        return 1;
    }
    if (path[n] != '/') {
        return 0;
    }
    /* 允许 0：/api/stats/class/0 表示「全部班级」 */
    if (!parse_int(path + n + 1, id) || *id < 0) {
        return 0;
    }
    return 1;
}

static int is_method(const Request *rq, const char *m)
{
    return strcmp(rq->method, m) == 0;
}

/*
 * /api/users/<id>/<action> 的解析。
 * path_id 只认「/<id>」结尾，多一段动作就失败，所以这里单独写一个。
 * 多余路径段（/api/users/5/reset/x）直接判不合法，避免出现意料外的路由。
 */
static int parse_user_action(const char *path, int *id, char *act, size_t cap)
{
    static const char prefix[] = "/api/users/";
    const char *p = path + (sizeof prefix - 1);
    char        digits[16];
    size_t      n = 0;

    while (*p >= '0' && *p <= '9' && n + 1 < sizeof digits) {
        digits[n++] = *p++;
    }
    digits[n] = '\0';
    if (n == 0 || *p != '/') {
        return 0;
    }
    p++;
    n = 0;
    while (p[n] != '\0' && n + 1 < cap) {
        act[n] = p[n];
        n++;
    }
    act[n] = '\0';
    if (n == 0) {
        return 0;
    }
    return parse_int(digits, id) && *id >= 0;
}

static void dispatch_api(Database *db, web_sock_t c, Request *rq, Session *ss)
{
    const char *p = rq->path;
    int         id = 0;

    /* 认证 */
    if (strcmp(p, "/api/logout") == 0 && is_method(rq, "POST")) {
        h_logout(c, rq);
        return;
    }
    if (strcmp(p, "/api/password") == 0 && is_method(rq, "POST")) {
        h_change_password(db, c, rq, ss);
        return;
    }
    if (strcmp(p, "/api/teacher/overview") == 0) {
        if (is_method(rq, "GET")) {
            h_teacher_overview(db, c, ss);
        } else {
            send_errorf(c, 405, "INVALID", "教师工作台只支持 GET");
        }
        return;
    }

    /* 备份与恢复（FR-26） */
    if (strcmp(p, "/api/backup/status") == 0) {
        if (is_method(rq, "GET")) {
            h_backup_status(db, c, ss);
        } else {
            send_errorf(c, 405, "INVALID", "不支持的方法");
        }
        return;
    }
    if (strcmp(p, "/api/backup/restore") == 0) {
        if (is_method(rq, "POST")) {
            h_backup_restore(db, c, rq, ss);
        } else {
            send_errorf(c, 405, "INVALID", "不支持的方法");
        }
        return;
    }

    /* 账号（FR-21） */
    if (strcmp(p, "/api/users") == 0) {
        if (is_method(rq, "GET")) {
            h_users_list(db, c, rq, ss);
        } else {
            send_errorf(c, 405, "INVALID", "不支持的方法");
        }
        return;
    }
    if (strncmp(p, "/api/users/", 11) == 0) {
        char act[16];
        int  uid = 0;

        memset(act, 0, sizeof act);
        if (parse_user_action(p, &uid, act, sizeof act)) {
            if (strcmp(act, "reset") == 0 && is_method(rq, "POST")) {
                h_user_reset(db, c, rq, uid, ss);
                return;
            }
            if (strcmp(act, "toggle") == 0 && is_method(rq, "POST")) {
                h_user_toggle(db, c, uid, ss);
                return;
            }
            send_errorf(c, 405, "INVALID", "该账号接口只支持 POST：reset / toggle");
            return;
        }
        send_errorf(c, 404, "NOT_FOUND", "接口不存在");
        return;
    }

    /* 学生批量操作（FR-28） */
    if (strcmp(p, "/api/students/batch-delete") == 0) {
        if (is_method(rq, "POST")) {
            h_students_batch_delete(db, c, rq, ss);
        } else {
            send_errorf(c, 405, "INVALID", "不支持的方法");
        }
        return;
    }
    if (strcmp(p, "/api/students/batch-update") == 0) {
        if (is_method(rq, "POST")) {
            h_students_batch_update(db, c, rq, ss);
        } else {
            send_errorf(c, 405, "INVALID", "不支持的方法");
        }
        return;
    }

    /* 学生 */
    if (strcmp(p, "/api/students") == 0) {
        if (is_method(rq, "GET")) {
            h_students_list(db, c, rq, ss);
        } else if (is_method(rq, "POST")) {
            h_student_create(db, c, rq, ss);
        } else {
            send_errorf(c, 405, "INVALID", "不支持的方法");
        }
        return;
    }
    if (strcmp(p, "/api/teacher/students") == 0) {
        if (is_method(rq, "GET")) {
            h_teacher_students(db, c, rq, ss);
        } else {
            send_errorf(c, 405, "INVALID", "不支持的方法");
        }
        return;
    }
    if (path_id(p, "/api/students", &id)) {
        if (is_method(rq, "GET")) {
            h_student_one(db, c, id, ss);
        } else if (is_method(rq, "PUT")) {
            h_student_update(db, c, rq, id, ss);
        } else if (is_method(rq, "DELETE")) {
            h_student_delete(db, c, id, ss);
        } else {
            send_errorf(c, 405, "INVALID", "不支持的方法");
        }
        return;
    }

    /* 班级 */
    if (strcmp(p, "/api/classes") == 0) {
        if (is_method(rq, "GET")) {
            h_classes_list(db, c, rq, ss);
        } else if (is_method(rq, "POST")) {
            h_class_create(db, c, rq, ss);
        } else {
            send_errorf(c, 405, "INVALID", "不支持的方法");
        }
        return;
    }
    if (path_id(p, "/api/classes", &id)) {
        if (is_method(rq, "PUT")) {
            h_class_update(db, c, rq, id, ss);
        } else if (is_method(rq, "DELETE")) {
            h_class_delete(db, c, id, ss);
        } else if (is_method(rq, "GET")) {
            Class *cl = cls_find(db, id);

            if (is_student_role(ss)) {
                deny_if_student(c, ss);
            } else if (cl == NULL) {
                send_errorf(c, 404, "NOT_FOUND", "班级不存在（编号 %d）", id);
            } else {
                Buf b;

                buf_init(&b);
                json_class(&b, cl, cls_student_count(db, id));
                send_ok_raw(c, b.p);
                buf_free(&b);
            }
        } else {
            send_errorf(c, 405, "INVALID", "不支持的方法");
        }
        return;
    }

    /* 课程 */
    if (strcmp(p, "/api/courses") == 0) {
        if (is_method(rq, "GET")) {
            h_courses_list(db, c, rq, ss);
        } else if (is_method(rq, "POST")) {
            h_course_create(db, c, rq, ss);
        } else {
            send_errorf(c, 405, "INVALID", "不支持的方法");
        }
        return;
    }
    if (path_id(p, "/api/courses", &id)) {
        if (is_method(rq, "PUT")) {
            h_course_update(db, c, rq, id, ss);
        } else if (is_method(rq, "DELETE")) {
            h_course_delete(db, c, id, ss);
        } else if (is_method(rq, "GET")) {
            Course *co = course_find(db, id);

            if (is_student_role(ss)) {
                deny_if_student(c, ss);
            } else if (co == NULL) {
                send_errorf(c, 404, "NOT_FOUND", "课程不存在（编号 %d）", id);
            } else {
                Buf b;

                buf_init(&b);
                json_course(&b, co);
                send_ok_raw(c, b.p);
                buf_free(&b);
            }
        } else {
            send_errorf(c, 405, "INVALID", "不支持的方法");
        }
        return;
    }

    /* 成绩 */
    if (strcmp(p, "/api/scores/history") == 0) {
        if (is_method(rq, "GET")) {
            h_score_history(db, c, rq, ss);
        } else {
            send_errorf(c, 405, "INVALID", "不支持的方法");
        }
        return;
    }

    /* 批量录分（FR-22）：路径含子段，必须排在 /api/scores 之前 */
    if (strcmp(p, "/api/scores/sheet") == 0) {
        if (is_method(rq, "GET")) {
            h_score_sheet(db, c, rq, ss);
        } else {
            send_errorf(c, 405, "INVALID", "不支持的方法");
        }
        return;
    }
    if (strcmp(p, "/api/scores/batch") == 0) {
        if (is_method(rq, "POST")) {
            h_score_batch(db, c, rq, ss);
        } else {
            send_errorf(c, 405, "INVALID", "不支持的方法");
        }
        return;
    }
    if (strcmp(p, "/api/scores") == 0) {
        if (is_method(rq, "GET")) {
            h_scores_get(db, c, rq, ss);
        } else if (is_method(rq, "POST")) {
            h_score_set(db, c, rq, ss);
        } else if (is_method(rq, "DELETE")) {
            h_score_delete(db, c, rq, ss);
        } else {
            send_errorf(c, 405, "INVALID", "不支持的方法");
        }
        return;
    }

    /* 统计 */
    if (path_id(p, "/api/stats/course", &id)) {
        h_stats_course(db, c, rq->query, id, ss);
        return;
    }
    if (path_id(p, "/api/stats/class", &id)) {
        h_stats_class(db, c, rq->query, id, ss);
        return;
    }
    if (path_id(p, "/api/stats/rank", &id)) {
        h_stats_rank(db, c, rq->query, id, ss);
        return;
    }
    if (path_id(p, "/api/stats/overview", &id)) {
        if (is_method(rq, "GET")) {
            h_stats_overview(db, c, rq->query, id, ss);
        } else {
            send_errorf(c, 405, "INVALID", "不支持的方法");
        }
        return;
    }
    if (path_id(p, "/api/stats/student", &id)) {
        h_stats_student(db, c, rq->query, id, ss);
        return;
    }

    /* 导出 */
    if (path_id(p, "/api/export/student", &id)) {
        if (is_method(rq, "POST")) {
            h_export(db, c, 0, id, rq->query, ss);
        } else {
            send_errorf(c, 405, "INVALID", "导出请用 POST");
        }
        return;
    }
    if (path_id(p, "/api/export/course", &id)) {
        if (is_method(rq, "POST")) {
            h_export(db, c, 1, id, rq->query, ss);
        } else {
            send_errorf(c, 405, "INVALID", "导出请用 POST");
        }
        return;
    }
    if (path_id(p, "/api/export/class", &id)) {
        if (is_method(rq, "POST")) {
            h_export(db, c, 2, id, rq->query, ss);
        } else {
            send_errorf(c, 405, "INVALID", "导出请用 POST");
        }
        return;
    }

    /* 批量导入：预检只算不写，提交才落盘 */
    if (strcmp(p, "/api/import/preview") == 0) {
        if (is_method(rq, "POST")) {
            h_import(db, c, rq, ss, 0);
        } else {
            send_error(c, 405, "INVALID", "预检请用 POST");
        }
        return;
    }
    if (strcmp(p, "/api/import/commit") == 0) {
        if (is_method(rq, "POST")) {
            h_import(db, c, rq, ss, 1);
        } else {
            send_error(c, 405, "INVALID", "提交请用 POST");
        }
        return;
    }

    /* 日志（FR-27）：导出要排在 /api/logs 之前，路径才会先命中 */
    if (strcmp(p, "/api/logs/export") == 0 && is_method(rq, "GET")) {
        h_logs_export(db, c, rq, ss);
        return;
    }
    if (strcmp(p, "/api/logs") == 0 && is_method(rq, "GET")) {
        h_logs(db, c, rq, ss);
        return;
    }

    send_errorf(c, 404, "NOT_FOUND", "接口不存在：%s", p);
}

static void handle_request(Database *db, web_sock_t c, Request *rq)
{
    /* 静态资源与导出文件不需要 token：浏览器新标签打开时带不了 Authorization */
    if (is_method(rq, "GET") && strncmp(rq->path, "/exports/", 9) == 0) {
        serve_export(db, c, rq->path);
        return;
    }

    if (strncmp(rq->path, "/api/", 5) == 0) {
        Session *ss;

        if (strcmp(rq->path, "/api/ping") == 0) {
            send_ok_raw(c, "\"pong\"");
            return;
        }
        if (strcmp(rq->path, "/api/login") == 0 && is_method(rq, "POST")) {
            h_login(db, c, rq);
            return;
        }
        if (!is_method(rq, "GET") && !is_method(rq, "POST") &&
            !is_method(rq, "PUT") && !is_method(rq, "DELETE")) {
            send_errorf(c, 405, "INVALID", "不支持的请求方法");
            return;
        }
        ss = session_find(rq->token);
        if (ss == NULL) {
            send_errorf(c, 401, "AUTH", "未登录或会话已过期，请重新登录");
            return;
        }
        dispatch_api(db, c, rq, ss);
        return;
    }

    if (!is_method(rq, "GET")) {
        send_errorf(c, 405, "INVALID", "不支持的请求方法");
        return;
    }
    if (strcmp(rq->path, "/") == 0) {
        serve_web_file(c, "/index.html");
        return;
    }
    if (strcmp(rq->path, "/favicon.ico") == 0) {
        send_response(c, 204, WEB_CT_TEXT, "", 0);
        return;
    }
    serve_web_file(c, rq->path);
}

/* ============================================================
 * 十六、服务主循环
 * ============================================================ */

int web_run(Database *db, int port)
{
    web_sock_t     srv;
    struct sockaddr_in addr;
    int            yes = 1;

    if (db == NULL) {
        return 1;
    }
    if (port <= 0 || port > 65535) {
        port = WEB_PORT_DEFAULT;
    }

#ifdef _WIN32
    {
        WSADATA wsa;

        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
            printf("网络初始化失败：无法加载 Winsock。\n");
            return 1;
        }
    }
#endif

    srv = socket(AF_INET, SOCK_STREAM, 0);
    if (srv == WEB_INVALID_SOCK) {
        printf("创建套接字失败。\n");
        return 1;
    }
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, (const char *)&yes, (int)sizeof yes);

    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);   /* 只监听 127.0.0.1 */
    addr.sin_port = htons((unsigned short)port);

    if (bind(srv, (struct sockaddr *)&addr, (int)sizeof addr) != 0) {
        printf("端口 %d 已被占用或无法绑定。请换一个端口，例如："
               "score_system.exe --web --port 8081\n", port);
        web_closesock(srv);
        return 1;
    }
    if (listen(srv, 16) != 0) {
        printf("监听端口失败。\n");
        web_closesock(srv);
        return 1;
    }

    printf("Web 界面已启动：http://127.0.0.1:%d\n", port);
    printf("按 Ctrl+C 停止\n");
    fflush(stdout);

    for (;;) {
        web_sock_t c = accept(srv, NULL, NULL);
        Request    rq;

        if (c == WEB_INVALID_SOCK) {
            continue;                      /* 单次 accept 失败不退出服务 */
        }
        if (http_read_request(c, &rq)) {
            handle_request(db, c, &rq);
        }
        if (rq.body != NULL) {
            free(rq.body);
        }
        web_closesock(c);
    }

    /* 正常路径不会走到这里；保留清理语句，便于将来加优雅退出 */
    web_closesock(srv);
    return 0;
}
