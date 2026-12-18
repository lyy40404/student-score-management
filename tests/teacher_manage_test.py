# -*- coding: utf-8 -*-
"""教师教学管理权限验收（会写入测试数据，仅用于独立副本）。

先启动使用原始 12 名学生演示数据的 Web 服务，再执行本脚本。
覆盖：本人课程内新增/修改/整批录入/删除成绩，任教学生个人信息，
以及他人课程、学生档案、账号、备份、日志、导入、导出等越权拒绝。
"""
import json
import os
import sys
import urllib.error
import urllib.parse
import urllib.request

BASE = os.environ.get("API_BASE", "http://127.0.0.1:8080").rstrip("/")
passed = 0
failed = 0


def check(name, ok, detail=""):
    global passed, failed
    if ok:
        passed += 1
        print("[通过] " + name)
    else:
        failed += 1
        print("[失败] " + name + ("：" + str(detail) if detail else ""))


def call(method, path, body=None, token=None):
    headers = {"Content-Type": "application/json"}
    if token:
        headers["Authorization"] = "Bearer " + token
    data = json.dumps(body, ensure_ascii=False).encode("utf-8") if body is not None else None
    req = urllib.request.Request(BASE + path, data=data, headers=headers, method=method)
    try:
        with urllib.request.urlopen(req, timeout=8) as res:
            return res.status, json.loads(res.read().decode("utf-8"))
    except urllib.error.HTTPError as e:
        try:
            return e.code, json.loads(e.read().decode("utf-8"))
        except Exception:
            return e.code, {}


def login(username, password):
    st, j = call("POST", "/api/login", {"username": username, "password": password})
    if st == 200 and j.get("ok"):
        return j["data"]["token"]
    raise RuntimeError("login failed: %s %s %s" % (username, st, j))


def main():
    wang = login("王力", "123456")
    chen = login("陈静", "123456")
    admin = login("admin", "admin123")
    student = login("32619500001", "123456")

    st, j = call("GET", "/api/courses?page_size=100", token=wang)
    check("教师课程列表只含本人任教课程", st == 200 and
          [c["course_no"] for c in j["data"]["items"]] == ["C001"] and j["data"]["total"] == 1, j)
    st, j = call("GET", "/api/scores?course_id=1", token=wang)
    check("教师读取本人课程成绩", st == 200 and j["data"]["total"] == 12, str(st))
    st, j = call("GET", "/api/scores/sheet?course_id=1", token=wang)
    check("教师读取本人课程成绩表", st == 200 and j["data"]["total"] == 12, str(st))
    for method, path, body in [
        ("GET", "/api/scores?course_id=2", None),
        ("GET", "/api/scores/sheet?course_id=2", None),
        ("GET", "/api/scores?student_id=1", None),
        ("POST", "/api/scores", {"student_id": 1, "course_id": 2, "usual": 99, "exam": 99}),
        ("POST", "/api/scores/batch", {"course_id": 2, "rows": [{"student_id": 1, "usual": 99, "exam": 99}]}),
        ("DELETE", "/api/scores?student_id=1&course_id=2", None),
    ]:
        st, j = call(method, path, body, wang)
        check("教师不能越权操作他人课程：" + method + " " + path, st == 403, str(st))
    st, j = call("GET", "/api/scores?course_id=2", token=admin)
    old = [x for x in j["data"]["items"] if x["student_id"] == 1][0]
    check("他人课程成绩未被越权修改", old["usual"] == 78 and old["exam"] == 85, old)

    st, j = call("POST", "/api/scores", {"student_id": 1, "course_id": 1, "usual": 81, "exam": 91}, wang)
    check("教师修改本人课程成绩", st == 200 and abs(j["data"]["final_score"] - 88.0) < 0.01, (st, j))
    st, j = call("GET", "/api/scores?course_id=1", token=wang)
    row = [x for x in j["data"]["items"] if x["student_id"] == 1][0]
    check("教师改分记录操作人", row["updated_by"] == "王力" and row["usual"] == 81, row)
    st, j = call("POST", "/api/scores/batch", {"course_id": 1, "rows": [{"student_id": 1, "usual": 80, "exam": 90}]}, wang)
    check("教师整批修改本人课程成绩", st == 200 and j["data"]["updated"] == 1, (st, j))

    st, j = call("POST", "/api/students", {
        "student_no": "32619500901", "name": "权限测试生", "gender": "男", "class_id": 1,
        "enroll_year": 2026, "phone": "13800000901", "email": "permtest@example.com", "active": 1,
    }, admin)
    new_id = j.get("data", {}).get("id", 0)
    check("管理员准备新增测试学生", st == 200 and new_id > 0, (st, j))
    st, j = call("GET", "/api/scores/sheet?course_id=1", token=wang)
    check("教师成绩表包含尚未录分的名单", st == 200 and
          any(x["student_id"] == new_id and not x["recorded"] for x in j["data"]["items"]), str(st))
    st, j = call("POST", "/api/scores", {"student_id": new_id, "course_id": 1, "usual": 70, "exam": 80}, wang)
    check("教师为本人课程新增成绩", st == 200 and abs(j["data"]["final_score"] - 77.0) < 0.01, (st, j))

    st, j = call("GET", "/api/teacher/students?keyword=32619500901", token=wang)
    item = (j.get("data", {}).get("items") or [{}])[0]
    check("教师可查看任教学生个人信息", st == 200 and j["data"]["total"] == 1 and
          item.get("phone") == "13800000901" and item.get("email") == "permtest@example.com" and
          item.get("class_name") == "物联261", j)
    st, j = call("GET", "/api/teacher/students?page_size=100", token=wang)
    check("任教学生名单按课程成绩去重", st == 200 and j["data"]["total"] == 13, str(st))
    st, j = call("GET", "/api/teacher/students?page_size=100", token=chen)
    check("其他教师看不到未录其课程的新生", st == 200 and j["data"]["total"] == 12 and
          all(x["student_no"] != "32619500901" for x in j["data"]["items"]), str(st))
    q = urllib.parse.urlencode({"class_id": 1, "keyword": "权限"})
    st, j = call("GET", "/api/teacher/students?" + q, token=wang)
    check("任教学生名单支持中文搜索和班级筛选", st == 200 and j["data"]["total"] == 1, (st, j))
    for token, who in [(admin, "管理员"), (student, "学生")]:
        st, j = call("GET", "/api/teacher/students", token=token)
        check(who + "不能访问教师学生名单", st == 403, str(st))

    st, j = call("DELETE", "/api/scores?student_id=%d&course_id=1" % new_id, token=wang)
    check("教师删除本人课程成绩", st == 200, (st, j))
    st, j = call("DELETE", "/api/scores?student_id=1&course_id=2", token=wang)
    check("教师不能删除他人课程成绩", st == 403, str(st))

    st, j = call("GET", "/api/students/1", token=student)
    check("学生仍可查看本人信息", st == 200 and j["data"]["id"] == 1, str(st))
    st, j = call("GET", "/api/students/2", token=student)
    check("学生不能查看其他学生信息", st == 403, str(st))

    forbidden = [
        ("GET", "/api/students", None),
        ("GET", "/api/students/1", None),
        ("POST", "/api/students", {"student_no": "32619500902", "name": "越权", "gender": "男", "class_id": 1, "enroll_year": 2026, "active": 1}),
        ("PUT", "/api/students/1", {"name": "越权"}),
        ("DELETE", "/api/students/1", None),
        ("GET", "/api/classes", None),
        ("POST", "/api/classes", {"name": "越权班", "grade_year": 2026}),
        ("POST", "/api/courses", {"course_no": "C999", "name": "越权课", "credit": 1, "hours": 16, "term": "2026-2027-1", "teacher": "王力", "category": 1}),
        ("PUT", "/api/courses/2", {"teacher": "王力"}),
        ("DELETE", "/api/courses/2", None),
        ("GET", "/api/users", None),
        ("POST", "/api/users/1/reset", {"password": "abcdef"}),
        ("GET", "/api/backup/status", None),
        ("POST", "/api/backup/restore", {}),
        ("GET", "/api/logs", None),
        ("POST", "/api/import/commit", {}),
        ("POST", "/api/export/course/1", None),
        ("GET", "/api/stats/course/1", None),
        ("GET", "/api/scores/history?course_no=C001", None),
    ]
    for method, path, body in forbidden:
        st, j = call(method, path, body, wang)
        check("教师仍被拒绝：" + method + " " + path, st == 403, str(st))
    for method, path, body in [
        ("GET", "/api/teacher/overview", None), ("GET", "/api/courses", None),
        ("GET", "/api/scores?course_id=1", None),
        ("POST", "/api/scores", {"student_id": 1, "course_id": 1, "usual": 100, "exam": 100}),
        ("DELETE", "/api/scores?student_id=1&course_id=1", None),
    ]:
        st, j = call(method, path, body, student)
        check("学生仍被拒绝：" + method + " " + path, st == 403, str(st))
    call("DELETE", "/api/students/%d" % new_id, token=admin)
    print("\n==== 结果 ====")
    print("通过 %d 项，失败 %d 项" % (passed, failed))
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
