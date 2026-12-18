#ifndef SCORE_MENU_H
#define SCORE_MENU_H

#include "storage.h"
#include "types.h"

/*
 * 菜单层（O-01）
 * --------------
 * 装配管理员菜单与学生菜单，以及三张表的打印函数。
 *
 * 分层约束（docs/04-BC任务包.md C-1）：
 *   服务函数不调用 ui_*，界面函数不直接操作数组，只调服务函数。
 *
 * 所以本文件的函数只做三件事：读输入、调服务函数、打印结果。
 * 所有业务判断都在 student.c / course.c / class.c / score.c / stats.c 里。
 *
 * 分页：列表超过 15 行分页，到页尾提示「回车继续，q 结束」（AC-56）。
 * 排序：学生按学号升序、课程按课程号升序、成绩按总评降序（AC-54、AC-55）。
 */

/* 管理员主菜单：学生/班级/课程/成绩/统计/导出/改口令/日志 */
void menu_admin(Database *db, const User *user);

/* 学生主菜单：我的信息/我的成绩/我的排名/改口令 */
void menu_student(Database *db, const User *user);

/* 修改口令流程，两个菜单共用 */
void menu_change_password(Database *db, const User *user);

#endif /* SCORE_MENU_H */
