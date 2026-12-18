#include <stdio.h>
#include <string.h>

#include "common.h"
#include "types.h"
#include "storage.h"
#include "auth.h"
#include "ui.h"
#include "utils.h"
#include "menu.h"
#include "web.h"

/*
 * 入口：初始化、打开数据、登录、按角色分发、退出保存。
 *
 * 菜单逻辑全部在 menu.c（C-7）。本文件只做三件事：
 *   1. 准备数据（db_open + auth_seed_defaults）
 *   2. 登录并按角色分发到 menu_admin / menu_student
 *   3. 退出时统一存盘
 *
 * 存盘放在退出时统一做，而不是每次修改都写：
 * 内存里的数组是唯一数据源，文件只在启动和退出时读写。
 */

static void login_flow(Database *db)
{
    char        username[CODE_LEN];
    char        password[64];
    const User *user = NULL;

    ui_clear();
    ui_title("登录");

    if (ui_read_line("  用户名: ", username, sizeof username) != 0) {
        return;
    }
    if (ui_read_line("  口令: ", password, sizeof password) != 0) {
        return;
    }

    /* FR-01：连续失败只提示不锁定 */
    if (auth_login(db, username, password, &user) != STATUS_OK) {
        printf("\n  用户名或口令错误。\n");
        audit_log(db, username, "LOGIN_FAIL", "登录失败");
        ui_pause();
        return;
    }

    audit_log(db, user->username, "LOGIN", "登录成功");

    if (user->role == ROLE_ADMIN) {
        menu_admin(db, user);
    } else if (user->role == ROLE_TEACHER) {
        printf("\n  教师账号请通过 Web 端登录：bin\\score_system.exe --web\n");
        ui_pause();
    } else {
        menu_student(db, user);
    }
}

/*
 * 解析启动参数。
 *   score_system.exe                     控制台模式（默认，行为与控制台版完全一致）
 *   score_system.exe --web               Web 模式，监听 127.0.0.1:8080
 *   score_system.exe --web --port 9000   Web 模式，指定端口
 * 返回 1 表示参数合法且要求 Web 模式；0 表示控制台模式；-1 表示参数错误（已打印原因）。
 */
static int parse_args(int argc, char *argv[], int *port)
{
    int p = 0;

    if (argc <= 1) {
        return 0;
    }
    if (strcmp(argv[1], "--web") != 0) {
        printf("未知参数：%s\n", argv[1]);
        printf("用法：score_system.exe [--web [--port 端口]]\n");
        return -1;
    }
    if (argc == 2) {
        *port = 8080;
        return 1;
    }
    if (argc != 4 || strcmp(argv[2], "--port") != 0) {
        printf("用法：score_system.exe --web [--port 端口]\n");
        return -1;
    }
    if (!parse_int(argv[3], &p) || p <= 0 || p > 65535) {
        printf("端口不合法：%s（应为 1 到 65535 之间的整数）\n", argv[3]);
        return -1;
    }
    *port = p;
    return 1;
}

int main(int argc, char *argv[])
{
    Database db;
    static const char *items[] = { "登录", "退出" };
    int web_mode;
    int port = 8080;
    int parsed;

    parsed = parse_args(argc, argv, &port);
    if (parsed < 0) {
        return 1;
    }
    web_mode = parsed;

    ui_init();

    /* 程序按相对路径读 data/，必须在项目根目录运行 */
    if (db_open(&db, "data") != STATUS_OK) {
        printf("数据目录打开失败，请在项目根目录下运行程序。\n");
        return 1;
    }

    auth_seed_defaults(&db);

    /* Web 模式：进入 HTTP 服务循环，不返回 */
    if (web_mode) {
        int rc = web_run(&db, port);

        db_close(&db);
        return rc;
    }

    for (;;) {
        int c;

        ui_clear();
        c = ui_menu(APP_NAME " v" APP_VERSION, items, 2);
        if (c != 1) {
            break;
        }
        login_flow(&db);
    }

    /* NFR-07：保存失败要提示，不能静默丢数据 */
    if (db_save(&db) != STATUS_OK) {
        printf("警告：数据保存失败，本次修改可能丢失。\n");
        db_close(&db);
        return 1;
    }

    db_close(&db);
    return 0;
}
