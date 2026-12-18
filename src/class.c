#include <string.h>

#include "class.h"
#include "utils.h"

/* 模块负责人：组员 B */

static int next_id(const Database *db)
{
    int max = 0;
    size_t i;

    for (i = 0; i < db->classes.count; i++) {
        if (db->classes.items[i].id > max) {
            max = db->classes.items[i].id;
        }
    }
    return max + 1;
}

Class *cls_find(Database *db, int id)
{
    size_t i;

    if (db == NULL) {
        return NULL;
    }
    for (i = 0; i < db->classes.count; i++) {
        if (db->classes.items[i].id == id) {
            return &db->classes.items[i];
        }
    }
    return NULL;
}

Class *cls_find_name(Database *db, const char *name)
{
    size_t i;

    if (db == NULL || name == NULL) {
        return NULL;
    }
    for (i = 0; i < db->classes.count; i++) {
        if (strcmp(db->classes.items[i].name, name) == 0) {
            return &db->classes.items[i];
        }
    }
    return NULL;
}

Status cls_validate(const Database *db, const Class *c, int ignore_id)
{
    size_t i;

    if (db == NULL || c == NULL) {
        return STATUS_ERR_INVALID;
    }
    if (!valid_name(c->name)) {
        return STATUS_ERR_INVALID;
    }
    if (c->major[0] != '\0' && !valid_name(c->major)) {
        return STATUS_ERR_INVALID;
    }
    if (c->advisor[0] != '\0' && !valid_name(c->advisor)) {
        return STATUS_ERR_INVALID;
    }
    if (c->grade_year < 2000 || c->grade_year > 2100) {
        return STATUS_ERR_INVALID;
    }
    for (i = 0; i < db->classes.count; i++) {
        const Class *o = &db->classes.items[i];
        if (o->id == ignore_id) {
            continue;
        }
        if (strcmp(o->name, c->name) == 0) {
            return STATUS_ERR_DUPLICATE;
        }
    }
    return STATUS_OK;
}

Status cls_add(Database *db, Class *c)
{
    Status st;

    if (db == NULL || c == NULL) {
        return STATUS_ERR_INVALID;
    }
    st = cls_validate(db, c, 0);
    if (st != STATUS_OK) {
        return st;
    }
    c->id = next_id(db);
    if (class_list_push(&db->classes, c) != 0) {
        return STATUS_ERR_MEMORY;
    }
    return STATUS_OK;
}

Status cls_update(Database *db, const Class *c)
{
    Status st;
    size_t i;

    if (db == NULL || c == NULL) {
        return STATUS_ERR_INVALID;
    }
    for (i = 0; i < db->classes.count; i++) {
        if (db->classes.items[i].id == c->id) {
            break;
        }
    }
    if (i == db->classes.count) {
        return STATUS_ERR_NOT_FOUND;
    }
    st = cls_validate(db, c, c->id);
    if (st != STATUS_OK) {
        return st;
    }
    db->classes.items[i] = *c;
    return STATUS_OK;
}

Status cls_remove(Database *db, int id)
{
    size_t i;

    if (db == NULL) {
        return STATUS_ERR_INVALID;
    }
    for (i = 0; i < db->classes.count; i++) {
        if (db->classes.items[i].id == id) {
            break;
        }
    }
    if (i == db->classes.count) {
        return STATUS_ERR_NOT_FOUND;
    }
    if (cls_student_count(db, id) > 0) {
        return STATUS_ERR_STATE;
    }
    if (i + 1 < db->classes.count) {
        memmove(&db->classes.items[i], &db->classes.items[i + 1],
                (db->classes.count - i - 1) * sizeof(Class));
    }
    db->classes.count--;
    return STATUS_OK;
}

Status cls_list(const Database *db, const char *keyword, ClassList *out)
{
    size_t i;

    if (db == NULL || out == NULL) {
        return STATUS_ERR_INVALID;
    }
    for (i = 0; i < db->classes.count; i++) {
        const Class *c = &db->classes.items[i];
        int hit = 1;

        if (keyword != NULL && keyword[0] != '\0') {
            hit = (strstr(c->name, keyword) != NULL) ||
                  (strstr(c->major, keyword) != NULL);
        }
        if (!hit) {
            continue;
        }
        if (class_list_push(out, c) != 0) {
            return STATUS_ERR_MEMORY;
        }
    }
    return STATUS_OK;
}

int cls_student_count(const Database *db, int class_id)
{
    size_t i;
    int n = 0;

    if (db == NULL) {
        return 0;
    }
    for (i = 0; i < db->students.count; i++) {
        if (db->students.items[i].class_id == class_id) {
            n++;
        }
    }
    return n;
}
