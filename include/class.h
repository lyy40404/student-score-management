#ifndef SCORE_CLASS_H
#define SCORE_CLASS_H

#include "storage.h"

Class *cls_find(Database *db, int id);
Class *cls_find_name(Database *db, const char *name);

/* 新增：内部生成 id；返回 STATUS_ERR_DUPLICATE 表示班级名重复 */
Status cls_add(Database *db, Class *c);
Status cls_update(Database *db, const Class *c);

/* 删除：班级下仍有学生时拒绝，返回 STATUS_ERR_STATE */
Status cls_remove(Database *db, int id);

/* 校验字段；ignore_id 为修改时排除自身，新增传 0 */
Status cls_validate(const Database *db, const Class *c, int ignore_id);

/* 按关键词（班级名/专业）模糊查询，keyword 为 NULL 或空表示全部 */
Status cls_list(const Database *db, const char *keyword, ClassList *out);

/* 班级在册学生数，用于删除前的检查与界面展示 */
int cls_student_count(const Database *db, int class_id);

#endif /* SCORE_CLASS_H */
