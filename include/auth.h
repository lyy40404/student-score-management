#ifndef SCORE_AUTH_H
#define SCORE_AUTH_H

#include "types.h"
#include "storage.h"

/*
 * 口令方案说明
 * ------------
 * 课程项目不引入 OpenSSL，采用「随机盐 + djb2 迭代 1000 次」的教学实现。
 * 它能防止明文落盘和简单的彩虹表，但强度不足以用于真实系统，报告中会写明。
 */

/* 校验用户名与口令，成功时把用户指针写入 out */
Status auth_login(const Database *db, const char *username,
                  const char *password, const User **out);

/* 计算口令哈希，输出 8 位十六进制字符串 */
void auth_hash(const char *password, const char *salt, char out[HASH_LEN]);

/* 生成 8 位十六进制随机盐 */
void auth_make_salt(char out[SALT_LEN]);

/* 修改口令：校验旧口令后写入新盐与新哈希，不负责存盘 */
Status auth_change_password(Database *db, int user_id,
                            const char *old_pwd, const char *new_pwd);

/*
 * 首次运行时建立默认账号：admin/admin123，给每个学生补一条 123456 的账号，
 * 并按课程中的任课教师姓名补教师账号（初始口令 123456）。
 * 幂等：已存在的账号不动，只补缺的（FR-20）。
 */
void auth_seed_defaults(Database *db);

/*
 * 给单个学生补登录账号（FR-20）。
 * 已有同学号账号时只校正 ref_id，不改口令、不改状态；缺则建 123456 账号。
 * 不负责存盘。返回 STATUS_OK / STATUS_ERR_INVALID / STATUS_ERR_MEMORY。
 */
Status auth_ensure_account(Database *db, const Student *s);

/*
 * 回收某个学生的登录账号（FR-20），按 role=学生 且 ref_id==student_id 删除。
 * 没有对应账号时返回 STATUS_ERR_NOT_FOUND，调用方一般忽略返回值。
 * 不负责存盘。
 */
Status auth_remove_account(Database *db, int student_id);

/* 统计"没有登录账号"的学生人数，启动自检与界面提示用（FR-20） */
int auth_count_missing(const Database *db);

/*
 * ---- 账号管理（FR-21）----
 * 这几个函数放在 auth.c 而不是 HTTP 层，是为了让哈希与账号状态只由一处代码写；
 * web.c 只负责取参数、判权限、发响应。
 */

/* 按用户名模糊列出账号（keyword 为空则全部），不排序、不分页 */
Status auth_user_list(const Database *db, const char *keyword, UserList *out);

/* 按 id 取账号，没有返回 NULL；返回的是库内指针，调用方不要保存过久 */
const User *auth_find_user(const Database *db, int user_id);

/* 管理员重置口令：不校验旧口令，直接写新盐新哈希；新口令至少 6 位；不负责存盘 */
Status auth_reset_password(Database *db, int user_id, const char *new_pwd);

/* 启用/停用账号（1/0）。管理员账号不允许停用（STATUS_ERR_STATE）；不负责存盘 */
Status auth_set_active(Database *db, int user_id, int active);

/*
 * 学生改学号时同步账号用户名（FR-20 遗留，并入 FR-21）。
 * 学生没有账号时什么也不做；新学号已被别的账号占用时返回 STATUS_ERR_DUPLICATE。
 */
Status auth_rename_student_account(Database *db, int student_id, const char *new_no);

#endif /* SCORE_AUTH_H */
