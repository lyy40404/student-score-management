#include <string.h>

#include "student.h"
#include "class.h"
#include "auth.h"
#include "utils.h"

/* 模块负责人：组员 B */

static int next_id(const Database *db)
{
    int max = 0;
    size_t i;

    for (i = 0; i < db->students.count; i++) {
        if (db->students.items[i].id > max) {
            max = db->students.items[i].id;
        }
    }
    return max + 1;
}

Student *student_find(Database *db, int id)
{
    size_t i;

    if (db == NULL) {
        return NULL;
    }
    for (i = 0; i < db->students.count; i++) {
        if (db->students.items[i].id == id) {
            return &db->students.items[i];
        }
    }
    return NULL;
}

Student *student_find_no(Database *db, const char *student_no)
{
    size_t i;

    if (db == NULL || student_no == NULL) {
        return NULL;
    }
    for (i = 0; i < db->students.count; i++) {
        if (strcmp(db->students.items[i].student_no, student_no) == 0) {
            return &db->students.items[i];
        }
    }
    return NULL;
}

Status student_validate(const Database *db, const Student *s, int ignore_id)
{
    size_t i;

    if (db == NULL || s == NULL) {
        return STATUS_ERR_INVALID;
    }
    if (!valid_code(s->student_no)) {
        return STATUS_ERR_INVALID;
    }
    if (!valid_name(s->name)) {
        return STATUS_ERR_INVALID;
    }
    if (strcmp(s->gender, "男") != 0 && strcmp(s->gender, "女") != 0) {
        return STATUS_ERR_INVALID;
    }
    if (s->enroll_year < 2000 || s->enroll_year > 2100) {
        return STATUS_ERR_INVALID;
    }
    if (s->active != 0 && s->active != 1) {
        return STATUS_ERR_INVALID;
    }
    if (s->class_id <= 0) {
        return STATUS_ERR_INVALID;
    }
    {
        size_t k;
        int class_exists = 0;

        for (k = 0; k < db->classes.count; k++) {
            if (db->classes.items[k].id == s->class_id) {
                class_exists = 1;
                break;
            }
        }
        if (!class_exists) {
            return STATUS_ERR_NOT_FOUND;
        }
    }
    for (i = 0; i < db->students.count; i++) {
        const Student *o = &db->students.items[i];
        if (o->id == ignore_id) {
            continue;
        }
        if (strcmp(o->student_no, s->student_no) == 0) {
            return STATUS_ERR_DUPLICATE;
        }
    }
    return STATUS_OK;
}

Status student_add(Database *db, Student *s)
{
    Status st;

    if (db == NULL || s == NULL) {
        return STATUS_ERR_INVALID;
    }
    st = student_validate(db, s, 0);
    if (st != STATUS_OK) {
        return st;
    }
    s->id = next_id(db);
    if (student_list_push(&db->students, s) != 0) {
        return STATUS_ERR_MEMORY;
    }
    return STATUS_OK;
}

Status student_update(Database *db, const Student *s)
{
    Status st;
    size_t i;

    if (db == NULL || s == NULL) {
        return STATUS_ERR_INVALID;
    }
    for (i = 0; i < db->students.count; i++) {
        if (db->students.items[i].id == s->id) {
            break;
        }
    }
    if (i == db->students.count) {
        return STATUS_ERR_NOT_FOUND;
    }
    st = student_validate(db, s, s->id);
    if (st != STATUS_OK) {
        return st;
    }

    /*
     * 改学号要同步账号用户名，否则账号还叫旧号：旧号能登录、新号登不进。
     * 同步失败（新学号已被别的账号占用）时整笔修改拒绝，不允许"学生改了、账号没改"。
     */
    if (strcmp(db->students.items[i].student_no, s->student_no) != 0) {
        st = auth_rename_student_account(db, s->id, s->student_no);
        if (st != STATUS_OK) {
            return st;
        }
    }

    db->students.items[i] = *s;
    return STATUS_OK;
}

Status student_remove(Database *db, int id)
{
    size_t i;
    size_t idx = 0;
    int found = 0;

    if (db == NULL) {
        return STATUS_ERR_INVALID;
    }
    for (i = 0; i < db->students.count; i++) {
        if (db->students.items[i].id == id) {
            idx = i;
            found = 1;
            break;
        }
    }
    if (!found) {
        return STATUS_ERR_NOT_FOUND;
    }

    /* 引用检查：该生还有成绩时不许删，先删成绩 */
    for (i = 0; i < db->scores.count; i++) {
        if (db->scores.items[i].student_id == id) {
            return STATUS_ERR_STATE;
        }
    }

    if (idx + 1 < db->students.count) {
        memmove(&db->students.items[idx], &db->students.items[idx + 1],
                (db->students.count - idx - 1) * sizeof(Student));
    }
    db->students.count--;

    /*
     * FR-20：学生走了账号不能留着，否则旧学号还能登录、ref_id 指向空记录。
     * 放在这里而不是各个调用点，控制台与 Web 两条删除路径天然一致。
     * 返回值忽略：本来就没有账号也算删除成功。
     */
    auth_remove_account(db, id);
    return STATUS_OK;
}

Status student_list(const Database *db, const char *keyword,
                    int class_id, StudentList *out)
{
    size_t i;

    if (db == NULL || out == NULL) {
        return STATUS_ERR_INVALID;
    }
    for (i = 0; i < db->students.count; i++) {
        const Student *s = &db->students.items[i];
        int hit = 1;

        if (class_id > 0 && s->class_id != class_id) {
            continue;
        }
        if (keyword != NULL && keyword[0] != '\0') {
            hit = (strstr(s->student_no, keyword) != NULL) ||
                  (strstr(s->name, keyword) != NULL);
        }
        if (!hit) {
            continue;
        }
        if (student_list_push(out, s) != 0) {
            return STATUS_ERR_MEMORY;
        }
    }
    return STATUS_OK;
}
