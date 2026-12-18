#ifndef SCORE_STUDENT_H
#define SCORE_STUDENT_H

#include "storage.h"

Student *student_find(Database *db, int id);
Student *student_find_no(Database *db, const char *student_no);

Status student_add(Database *db, Student *s);
Status student_update(Database *db, const Student *s);

/* 删除：该生已有成绩记录时拒绝，返回 STATUS_ERR_STATE */
Status student_remove(Database *db, int id);

/* 校验：学号唯一、班级存在、性别取值、状态取值；ignore_id 新增传 0 */
Status student_validate(const Database *db, const Student *s, int ignore_id);

/* 条件查询：keyword 匹配学号或姓名，class_id 为 0 表示不限班级 */
Status student_list(const Database *db, const char *keyword,
                    int class_id, StudentList *out);

#endif /* SCORE_STUDENT_H */
