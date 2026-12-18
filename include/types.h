#ifndef SCORE_TYPES_H
#define SCORE_TYPES_H

#include <stddef.h>
#include "common.h"

/* ---------- 枚举 ---------- */

typedef enum {
    ROLE_ADMIN   = 1,   /* 管理员：全部功能 */
    ROLE_STUDENT = 2,   /* 学生：只读本人信息与成绩 */
    ROLE_TEACHER = 3    /* 教师：只读本人任教课程及其成绩 */
} Role;

typedef enum {
    CATEGORY_REQUIRED = 1,   /* 必修 */
    CATEGORY_ELECTIVE = 2    /* 选修 */
} Category;

/*
 * 成绩状态（FR-25）。统计口径：
 *   正常  —— 全部指标计入
 *   缺考  —— 计入人数与平均分（按 0 分），计为不及格，不计 GPA
 *   缓考  —— 整体排除，不算人数、不算平均、不算 GPA
 *   免修  —— 同缓考
 *   违纪  —— 同缺考
 */
typedef enum {
    SCORE_NORMAL   = 0,
    SCORE_ABSENT   = 1,
    SCORE_DEFERRED = 2,
    SCORE_EXEMPT   = 3,
    SCORE_CHEAT    = 4
} ScoreStatus;

/* ---------- 实体 ---------- */

/* 班级：学生归属，统计按班级分组 */
typedef struct {
    int  id;
    char name[NAME_LEN];      /* 如 物联261 */
    char major[NAME_LEN];     /* 专业 */
    int  grade_year;          /* 入学年份 */
    char advisor[NAME_LEN];   /* 班主任 */
} Class;

/* 学生 */
typedef struct {
    int  id;
    char student_no[CODE_LEN];
    char name[NAME_LEN];
    char gender[8];
    int  class_id;
    int  enroll_year;
    char phone[20];
    char email[TEXT_LEN];
    int  active;              /* 1 在读，0 离校 */
} Student;

/* 课程：一门课在一个学期开一次，授课教师暂存姓名 */
typedef struct {
    int    id;
    char   course_no[CODE_LEN];
    char   name[NAME_LEN];
    double credit;            /* 学分 */
    int    hours;             /* 学时 */
    char   term[TERM_LEN];    /* 如 2025-2026-1 */
    char   teacher[NAME_LEN];
    int    category;          /* Category */
} Course;

/* 成绩：一名学生一门课一条记录 */
typedef struct {
    int    id;
    int    student_id;
    int    course_id;
    double usual;             /* 平时分 */
    double exam;              /* 期末分 */
    double final_score;       /* 总评 = 平时 * 0.3 + 期末 * 0.7 */
    char   updated_at[20];    /* YYYY-MM-DD HH:MM:SS */
    int    status;            /* ScoreStatus，见上方口径说明 */
    char   updated_by[CODE_LEN]; /* 最后修改人账号，导入或旧数据为空 */
} Score;

/* 登录账号：学生账号通过 ref_id 指向学生记录；教师用户名即任课教师姓名 */
typedef struct {
    int  id;
    char username[CODE_LEN];
    char salt[SALT_LEN];
    char pwd_hash[HASH_LEN];
    Role role;
    int  ref_id;              /* 学生账号指向 students.id；管理员为 0 */
    int  active;
} User;

/* ---------- 动态数组 ---------- */

typedef struct { Class   *items; size_t count; size_t capacity; } ClassList;
typedef struct { Student *items; size_t count; size_t capacity; } StudentList;
typedef struct { Course  *items; size_t count; size_t capacity; } CourseList;
typedef struct { Score   *items; size_t count; size_t capacity; } ScoreList;
typedef struct { User    *items; size_t count; size_t capacity; } UserList;

void class_list_init(ClassList *list);
int  class_list_push(ClassList *list, const Class *item);
void class_list_free(ClassList *list);

void student_list_init(StudentList *list);
int  student_list_push(StudentList *list, const Student *item);
void student_list_free(StudentList *list);

void course_list_init(CourseList *list);
int  course_list_push(CourseList *list, const Course *item);
void course_list_free(CourseList *list);

void score_list_init(ScoreList *list);
int  score_list_push(ScoreList *list, const Score *item);
void score_list_free(ScoreList *list);

void user_list_init(UserList *list);
int  user_list_push(UserList *list, const User *item);
void user_list_free(UserList *list);

#endif /* SCORE_TYPES_H */
