#ifndef SCORE_COURSE_H
#define SCORE_COURSE_H

#include "storage.h"

Course *course_find(Database *db, int id);
Course *course_find_no(Database *db, const char *course_no);

Status course_add(Database *db, Course *c);
Status course_update(Database *db, const Course *c);

/* 删除：已有成绩记录时拒绝，返回 STATUS_ERR_STATE */
Status course_remove(Database *db, int id);

/* 校验：课程号唯一、学分 0.5~20、学时 0~300、学期格式、类别取值 */
Status course_validate(const Database *db, const Course *c, int ignore_id);

/* keyword 匹配课程号或课程名；term 为 NULL 或空表示不限学期 */
Status course_list(const Database *db, const char *keyword,
                   const char *term, CourseList *out);

#endif /* SCORE_COURSE_H */
