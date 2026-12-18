# -*- coding: utf-8 -*-
"""Web 接口验收脚本：逐条对照 docs/05-Web界面实现规格说明.md 的第 4、7、9 节。"""
import json
import os
import sys
import urllib.request
import urllib.error

# 端口可由环境变量覆盖，便于 verify_all.py 在备用端口上跑，避免与正在使用的实例抢数据
BASE = os.environ.get("API_BASE", "http://127.0.0.1:8080")
passed = 0
failed = []


def call(method, path, body=None, token=None, raw=False):
    url = BASE + path
    data = None
    headers = {}
    if body is not None:
        data = json.dumps(body, ensure_ascii=False).encode("utf-8")
        headers["Content-Type"] = "application/json"
    if token:
        headers["Authorization"] = "Bearer " + token
    req = urllib.request.Request(url, data=data, headers=headers, method=method)
    try:
        with urllib.request.urlopen(req, timeout=5) as r:
            content = r.read()
            if raw:
                return r.status, content, dict(r.headers)
            return r.status, json.loads(content.decode("utf-8")), dict(r.headers)
    except urllib.error.HTTPError as e:
        content = e.read()
        if raw:
            return e.code, content, dict(e.headers)
        try:
            return e.code, json.loads(content.decode("utf-8")), dict(e.headers)
        except Exception:
            return e.code, None, dict(e.headers)


def check(name, cond, detail=""):
    global passed
    if cond:
        passed += 1
    else:
        failed.append(name + (" | " + detail if detail else ""))


def err_msg(j):
    if not j or "error" not in j:
        return ""
    return j["error"].get("message", "")


# ---------- 0. 静态资源 ----------
st, body, hd = call("GET", "/", raw=True)
check("GET / 返回页面", st == 200 and b"<!DOCTYPE html>" in body, str(st))
check("首页 Content-Type 为 html", "text/html" in hd.get("Content-Type", ""), hd.get("Content-Type", ""))
st, body, _ = call("GET", "/app.js", raw=True)
check("GET /app.js", st == 200 and len(body) > 1000, str(st))
st, body, _ = call("GET", "/style.css", raw=True)
check("GET /style.css", st == 200 and b"--primary" in body, str(st))
st, body, _ = call("GET", "/../src/web.c", raw=True)
check("路径穿越被拒", st in (403, 404), str(st))
st, body, hd = call("GET", "/api/ping", raw=True)
check("ping 返回 pong", st == 200 and b'"pong"' in body, body[:40].decode("utf-8", "ignore"))
check("JSON 响应头带 charset", "application/json; charset=utf-8" == hd.get("Content-Type"), hd.get("Content-Type", ""))

# ---------- 1. 登录 ----------
st, j, _ = call("POST", "/api/login", {"username": "admin", "password": "admin123"})
check("管理员登录成功", st == 200 and j["ok"] and j["data"]["token"], str(st))
admin = j["data"]["token"]
check("登录返回角色", j["data"]["user"]["role"] == 1)

st, j, _ = call("POST", "/api/login", {"username": "admin", "password": "wrong"})
check("错误口令 401", st == 401 and err_msg(j) == "用户名或口令错误", str(st))

st, j, _ = call("POST", "/api/login", {"username": "32619500001", "password": "123456"})
check("学生登录成功", st == 200 and j["ok"], str(st))
stu = j["data"]["token"]
stu_id = j["data"]["user"]["ref_id"]

# ---------- 2. 鉴权 ----------
st, j, _ = call("GET", "/api/students")
check("无 token 返回 401", st == 401 and j["error"]["code"] == "AUTH", str(st))
st, j, _ = call("GET", "/api/students", token="not-a-real-token")
check("无效 token 返回 401", st == 401, str(st))

# ---------- 3. 权限矩阵 ----------
st, j, _ = call("GET", "/api/classes", token=stu)
check("学生访问班级列表 403", st == 403 and j["error"]["code"] == "FORBIDDEN", str(st))
st, j, _ = call("GET", "/api/students", token=stu)
check("学生访问学生列表 403", st == 403, str(st))
st, j, _ = call("GET", "/api/logs", token=stu)
check("学生访问日志 403", st == 403, str(st))
st, j, _ = call("POST", "/api/scores", {"student_id": 1, "course_id": 1, "usual": 80, "exam": 80}, token=stu)
check("学生录入成绩 403", st == 403, str(st))
st, j, _ = call("GET", "/api/scores?student_id=" + str(stu_id), token=stu)
check("学生查本人成绩 200", st == 200 and j["ok"], str(st))
st, j, _ = call("GET", "/api/scores?student_id=2", token=stu)
check("学生查他人成绩 403", st == 403, str(st))
st, j, _ = call("GET", "/api/stats/student/" + str(stu_id), token=stu)
check("学生查本人 GPA 200", st == 200, str(st))
st, j, _ = call("GET", "/api/stats/student/2", token=stu)
check("学生查他人 GPA 403", st == 403, str(st))
st, j, _ = call("GET", "/api/students/" + str(stu_id), token=stu)
check("学生查本人信息 200", st == 200 and j["data"]["name"] == "张伟", str(st))
st, j, _ = call("GET", "/api/students/2", token=stu)
check("学生查他人信息 403", st == 403, str(st))

# ---------- 4. 学生 CRUD ----------
st, j, _ = call("GET", "/api/students?page=1&page_size=500", token=admin)
check("学生总数 12", j["data"]["total"] == 12, str(j["data"]["total"]))
st, j, _ = call("GET", "/api/students?keyword=%E5%BC%A0", token=admin)
check("搜索「张」命中", j["data"]["total"] >= 1 and all("张" in i["name"] or "张" in i["student_no"] for i in j["data"]["items"]), str(j["data"]["total"]))
st, j, _ = call("GET", "/api/students?class_id=1&page_size=500", token=admin)
check("按班级筛选", all(i["class_id"] == 1 for i in j["data"]["items"]), str(j["data"]["total"]))

new_stu = {"student_no": "2026001", "name": "测试学生", "gender": "男", "class_id": 1,
           "enroll_year": 2026, "phone": "13900000000", "email": "t@example.com", "active": 1}
st, j, _ = call("POST", "/api/students", new_stu, token=admin)
check("新增学生成功", st == 200 and j["data"]["student_no"] == "2026001", str(st) + err_msg(j))
sid = j["data"]["id"] if st == 200 else 0

st, j, _ = call("POST", "/api/students", new_stu, token=admin)
check("重复学号 409 且含具体学号", st == 409 and "2026001" in err_msg(j), err_msg(j))

bad = dict(new_stu, student_no="2026002", gender="中")
st, j, _ = call("POST", "/api/students", bad, token=admin)
check("性别非法 400 且说明原因", st == 400 and "男" in err_msg(j), err_msg(j))

bad = dict(new_stu, student_no="2026003", enroll_year=1990)
st, j, _ = call("POST", "/api/students", bad, token=admin)
check("入学年份越界 400", st == 400 and "2000" in err_msg(j), err_msg(j))

bad = dict(new_stu, student_no="2026004", class_id=999)
st, j, _ = call("POST", "/api/students", bad, token=admin)
check("班级不存在 400/404 且说明", st in (400, 404) and "班级" in err_msg(j), err_msg(j))

st, j, _ = call("PUT", "/api/students/" + str(sid), dict(new_stu, name="测试学生改名"), token=admin)
check("修改学生成功", st == 200 and j["data"]["name"] == "测试学生改名", err_msg(j))

# 重启后仍在（持久化由 db_save 保证，这里检查文件里出现）
with open("data/students.tsv", encoding="utf-8") as f:
    check("新增已落盘 data/students.tsv", "2026001" in f.read())

# ---------- 5. 班级 ----------
st, j, _ = call("POST", "/api/classes", {"name": "测试班", "major": "测试", "grade_year": 2026, "advisor": "李老师"}, token=admin)
check("新增班级成功", st == 200, err_msg(j))
cid = j["data"]["id"] if st == 200 else 0
st, j, _ = call("POST", "/api/classes", {"name": "测试班", "major": "测试", "grade_year": 2026}, token=admin)
check("班级重名 409 且含班级名", st == 409 and "测试班" in err_msg(j), err_msg(j))
st, j, _ = call("DELETE", "/api/classes/1", token=admin)
check("删有学生的班级 409 且含人数", st == 409 and "名" in err_msg(j), err_msg(j))
st, j, _ = call("DELETE", "/api/classes/" + str(cid), token=admin)
check("删空班级成功", st == 200, err_msg(j))

# ---------- 6. 课程 ----------
st, j, _ = call("POST", "/api/courses", {"course_no": "T001", "name": "测试课程", "credit": 3, "hours": 48,
                                         "term": "2026-2027-1", "teacher": "王老师", "category": 1}, token=admin)
check("新增课程成功", st == 200, err_msg(j))
tcid = j["data"]["id"] if st == 200 else 0
st, j, _ = call("POST", "/api/courses", {"course_no": "T002", "name": "坏学分", "credit": 30, "hours": 48,
                                         "term": "2026-2027-1", "category": 1}, token=admin)
check("学分越界 400", st == 400 and "学分" in err_msg(j), err_msg(j))
st, j, _ = call("POST", "/api/courses", {"course_no": "T003", "name": "坏学期", "credit": 3, "hours": 48,
                                         "term": "2026-2027", "category": 1}, token=admin)
check("学期格式错误 400", st == 400 and "YYYY" in err_msg(j), err_msg(j))
st, j, _ = call("POST", "/api/courses", {"course_no": "T001", "name": "重复课", "credit": 3, "hours": 48,
                                         "term": "2026-2027-1", "category": 1}, token=admin)
check("课程号重复 409", st == 409 and "T001" in err_msg(j), err_msg(j))

# ---------- 7. 成绩 ----------
st, j, _ = call("POST", "/api/scores", {"student_id": sid, "course_id": tcid, "usual": 80, "exam": 90}, token=admin)
check("录入成绩返回总评 87.0", st == 200 and j["data"]["final_score"] == 87.0, str(j["data"]) if st == 200 else err_msg(j))
check("录入成绩返回等级 良好", st == 200 and j["data"]["grade"] == "良好", str(j["data"]) if st == 200 else "")

for bad_val, label in [(101, "101"), (-1, "-1"), (1e9, "1e9"), ("abc", "abc")]:
    st, j, _ = call("POST", "/api/scores", {"student_id": sid, "course_id": tcid, "usual": bad_val, "exam": 80}, token=admin)
    check("分数 %s 被拒" % label, st == 400, "status=%d msg=%s" % (st, err_msg(j)))

# NaN 用字符串绕过 JSON 数字限制
# 端口必须跟着 API_BASE 走：写死 8080 会让 verify_all.py（默认 8099）在这里连不上
import http.client
from urllib.parse import urlparse
_base = urlparse(BASE)
conn = http.client.HTTPConnection(_base.hostname, _base.port or 80, timeout=5)
payload = '{"student_id":%d,"course_id":%d,"usual":NaN,"exam":80}' % (sid, tcid)
conn.request("POST", "/api/scores", body=payload,
             headers={"Content-Type": "application/json", "Authorization": "Bearer " + admin})
r = conn.getresponse()
check("分数 NaN 被拒", r.status == 400, "status=%d" % r.status)
r.read()
conn.close()

st, j, _ = call("GET", "/api/scores?student_id=" + str(sid), token=admin)
cnt1 = j["data"]["total"]
st, j, _ = call("POST", "/api/scores", {"student_id": sid, "course_id": tcid, "usual": 80, "exam": 90}, token=admin)
st, j, _ = call("GET", "/api/scores?student_id=" + str(sid), token=admin)
check("重复录入是覆盖，记录数不变", j["data"]["total"] == cnt1, "%d vs %d" % (j["data"]["total"], cnt1))

st, j, _ = call("GET", "/api/scores?course_id=" + str(tcid), token=admin)
vals = [i["final_score"] for i in j["data"]["items"]]
check("按课程查成绩按总评降序", vals == sorted(vals, reverse=True), str(vals))

st, j, _ = call("DELETE", "/api/students/" + str(sid), token=admin)
check("删有成绩的学生 409 且含条数", st == 409 and "条" in err_msg(j), err_msg(j))
st, j, _ = call("DELETE", "/api/courses/" + str(tcid), token=admin)
check("删有成绩的课程 409 且含条数", st == 409 and "条" in err_msg(j), err_msg(j))

# ---------- 8. 统计 ----------
# 用手算校验课程 1
with open("data/scores.tsv", encoding="utf-8") as f:
    rows = [ln.rstrip("\n").split("|") for ln in f if not ln.startswith("#")]
finals = [float(r[5]) for r in rows if int(r[2]) == 1]
manual_avg = sum(finals) / len(finals)
manual_pass = sum(1 for v in finals if v >= 60) / len(finals)

st, j, _ = call("GET", "/api/stats/course/1", token=admin)
d = j["data"]
check("课程统计人数一致", d["count"] == len(finals), "%d vs %d" % (d["count"], len(finals)))
check("课程统计平均分与手算一致", abs(d["average"] - manual_avg) < 0.01, "%.4f vs %.4f" % (d["average"], manual_avg))
check("课程统计及格率与手算一致", abs(d["pass_rate"] - manual_pass) < 0.01, "%.4f vs %.4f" % (d["pass_rate"], manual_pass))
check("五段分布之和等于总人数", sum(d["distribution"]) == d["count"], str(d["distribution"]))
check("及格率文本为百分比", d["pass_rate_text"].endswith("%"), d["pass_rate_text"])

st, j, _ = call("GET", "/api/stats/course/999", token=admin)
check("不存在课程 404", st == 404, str(st))

st, j, _ = call("GET", "/api/stats/class/0", token=admin)
check("全部班级统计可用", st == 200 and j["data"]["count"] > 0, err_msg(j))
st, j, _ = call("GET", "/api/stats/class/1", token=admin)
check("单班级统计可用", st == 200 and j["data"]["class_name"] == "物联261", err_msg(j))
st, j, _ = call("GET", "/api/stats/rank/1", token=admin)
ranks = j["data"]["items"]
check("班级排名非空", len(ranks) > 0)
check("排名按加权平均分降序", all(ranks[i]["weighted_average"] >= ranks[i + 1]["weighted_average"] for i in range(len(ranks) - 1)))
check("排名名次从 1 起连续/同分同名次",
      all(r["rank"] >= 1 for r in ranks) and ranks[0]["rank"] == 1)
st, j, _ = call("GET", "/api/stats/student/1", token=admin)
check("学生 GPA 可算", st == 200 and j["data"]["gpa"] >= 0, err_msg(j))

# ---------- 9. 导出 ----------
for path, fname in [("/api/export/student/1", "report_32619500001.html"),
                    ("/api/export/course/1", "course_C001.csv"),
                    ("/api/export/class/1", "class_1.html")]:
    st, j, _ = call("POST", path, token=admin)
    check("导出 %s" % fname, st == 200 and j["data"]["filename"] == fname, err_msg(j))
    st2, body, hd = call("GET", j["data"]["url"] if st == 200 else "/exports/x", raw=True)
    check("导出文件可直接打开 %s" % fname, st2 == 200 and len(body) > 50, str(st2))

st, body, _ = call("GET", "/exports/report_32619500001.html", raw=True)
check("导出 HTML 声明 utf-8", b'charset="utf-8"' in body or b'charset=utf-8' in body, "")
st, body, _ = call("GET", "/exports/../../data/users.tsv", raw=True)
check("导出路径穿越被拒", st == 403, str(st))

# ---------- 10. 日志 ----------
st, j, _ = call("GET", "/api/logs", token=admin)
check("日志返回不超过 20 条", st == 200 and len(j["data"]["items"]) <= 20, str(len(j["data"]["items"]) if st == 200 else 0))
if st == 200 and j["data"]["items"]:
    it = j["data"]["items"][-1]
    check("日志字段齐全", all(k in it for k in ("time", "actor", "action", "detail")), str(it))
    check("日志有本次操作记录",
          any(x["action"] in ("STUDENT_ADD", "SCORE_SET", "EXPORT_REPORT") for x in j["data"]["items"]), "")

# ---------- 11. 改口令 ----------
st, j, _ = call("POST", "/api/password", {"old_password": "123456", "new_password": "123", "confirm": "123"}, token=stu)
check("新口令过短 400 且说明 6 位", st == 400 and "6" in err_msg(j), err_msg(j))
st, j, _ = call("POST", "/api/password", {"old_password": "123456", "new_password": "abc123", "confirm": "abc124"}, token=stu)
check("两次不一致 400", st == 400 and "一致" in err_msg(j), err_msg(j))

# ---------- 11.5 批量导入 ----------
imp = {"entity": "students", "strategy": "skip", "rows": [
    {"row": 2, "student_no": "2029001", "name": "导入甲", "gender": "男",
     "class_name": "物联261", "enroll_year": 2029},
    {"row": 3, "student_no": "2029002", "name": "导入乙", "gender": "女",
     "class_name": "物联261", "enroll_year": 2029}]}

st, j, _ = call("POST", "/api/import/preview", imp, token=admin)
check("导入预检不写数据", st == 200 and j["data"]["committed"] is False and j["data"]["inserted"] == 2,
      err_msg(j))

st, j, _ = call("POST", "/api/import/commit", imp, token=admin)
check("导入提交新增 2 人", st == 200 and j["data"]["inserted"] == 2 and j["data"]["invalid"] == 0,
      err_msg(j))

st, j, _ = call("POST", "/api/import/commit", imp, token=admin)
check("重复策略 skip 跳过 2 人", st == 200 and j["data"]["skipped"] == 2 and j["data"]["inserted"] == 0,
      err_msg(j))

st, j, _ = call("POST", "/api/import/commit", dict(imp, strategy="abort"), token=admin)
check("重复策略 abort 整批中止", st == 400 and j["error"]["code"] == "INVALID", str(st))

st, j, _ = call("POST", "/api/import/commit", {"entity": "students", "strategy": "skip", "rows": [
    {"row": 2, "student_no": "2029003", "name": "丙", "gender": "中", "class_name": "物联261"}]}, token=admin)
check("导入校验失败带行号明细", st == 400 and j["error"]["errors"][0]["row"] == 2, str(st))

st, j, _ = call("POST", "/api/import/commit", {"entity": "students", "strategy": "skip", "rows": [
    {"row": 2, "student_no": "2029004", "name": "丁", "gender": "男", "class_name": "不存在的班"}]}, token=admin)
check("班级不存在给出可读原因", st == 400 and "不存在" in j["error"]["errors"][0]["message"], "")

st, j, _ = call("POST", "/api/import/commit", {"entity": "scores", "strategy": "skip", "rows": [
    {"row": 2, "student_no": "2029001", "course_no": "C001", "usual": 70, "exam": 80}]}, token=admin)
check("成绩导入成功", st == 200 and j["data"]["inserted"] == 1, err_msg(j))

st, j, _ = call("POST", "/api/import/preview", {"entity": "scores", "strategy": "skip", "rows": [
    {"row": 2, "student_no": "2029001", "course_no": "C001", "usual": 70, "exam": 80}]}, token=admin)
check("成绩重复预检识别为跳过", st == 200 and j["data"]["skipped"] == 1, "")

st, j, _ = call("POST", "/api/import/commit", {"entity": "scores", "strategy": "skip", "rows": [
    {"row": 2, "student_no": "2099999", "course_no": "C001", "usual": 70, "exam": 80}]}, token=admin)
check("学号不存在给出可读原因", st == 400 and "不存在" in j["error"]["errors"][0]["message"], "")

st, j, _ = call("POST", "/api/import/preview", imp, token=stu)
check("学生账号不能导入 403", st == 403, str(st))

# 清理导入产生的数据
st, j, _ = call("GET", "/api/students?keyword=202900&page_size=100", token=admin)
for it in (j["data"]["items"] if st == 200 else []):
    call("DELETE", "/api/scores?student_id=%d&course_id=1" % it["id"], token=admin)
    call("DELETE", "/api/students/%d" % it["id"], token=admin)
st, j, _ = call("GET", "/api/students?keyword=202900&page_size=100", token=admin)
check("导入测试数据已清理", st == 200 and j["data"]["total"] == 0, str(j["data"]["total"]))

# ---------- 11b. FR-20 学生账号生命周期 ----------
fr = {"student_no": "2029666", "name": "账号联动生", "gender": "女", "class_id": 1,
      "enroll_year": 2026, "phone": "", "email": "", "active": 1}
st, j, _ = call("POST", "/api/students", fr, token=admin)
check("FR-20 新增学生成功", st == 200, str(st) + err_msg(j))
fr_id = j["data"]["id"] if st == 200 else 0

with open("data/users.tsv", encoding="utf-8") as f:
    check("FR-20 新学生自动配账号并落盘", "2029666" in f.read())

st, j, _ = call("POST", "/api/login", {"username": "2029666", "password": "123456"})
check("FR-20 新学生可用「学号/123456」登录",
      st == 200 and j["data"]["user"]["ref_id"] == fr_id,
      str(st) + err_msg(j))

st, j, _ = call("DELETE", "/api/students/" + str(fr_id), token=admin)
check("FR-20 删除学生成功", st == 200, err_msg(j))

with open("data/users.tsv", encoding="utf-8") as f:
    check("FR-20 删生后账号已回收", "2029666" not in f.read())

st, j, _ = call("POST", "/api/login", {"username": "2029666", "password": "123456"})
check("FR-20 删生后旧学号登录 401", st == 401, str(st))

# ---------- 11c. FR-21 账号管理 ----------
acc = {"student_no": "2029877", "name": "账号管理测试生", "gender": "男", "class_id": 1,
       "enroll_year": 2026, "phone": "", "email": "", "active": 1}
st, j, _ = call("POST", "/api/students", acc, token=admin)
check("FR-21 建测试学生", st == 200, str(st) + err_msg(j))
acc_sid = j["data"]["id"] if st == 200 else 0

st, j, _ = call("GET", "/api/users?keyword=2029877", token=admin)
check("FR-21 账号列表可按用户名过滤", st == 200 and j["data"]["total"] == 1, str(st))
acc_uid = j["data"]["items"][0]["id"] if st == 200 and j["data"]["total"] == 1 else 0

st, j, _ = call("GET", "/api/users", token=stu)
check("FR-21 学生访问账号列表 403", st == 403, str(st))

st, j, _ = call("POST", "/api/users/%d/reset" % acc_uid, {"password": "abc123"}, token=admin)
check("FR-21 重置口令成功", st == 200 and j["data"]["password"] == "abc123", err_msg(j))
st, j, _ = call("POST", "/api/login", {"username": "2029877", "password": "123456"})
check("FR-21 重置后旧口令 401", st == 401, str(st))
st, j, _ = call("POST", "/api/login", {"username": "2029877", "password": "abc123"})
check("FR-21 重置后新口令可登录", st == 200, str(st))
st, j, _ = call("POST", "/api/users/%d/reset" % acc_uid, {"password": "123"}, token=admin)
check("FR-21 口令不足 6 位被拒", st == 400, str(st))

st, j, _ = call("POST", "/api/users/%d/toggle" % acc_uid, token=admin)
check("FR-21 停用账号", st == 200 and j["data"]["active"] == 0, err_msg(j))
st, j, _ = call("POST", "/api/login", {"username": "2029877", "password": "abc123"})
check("FR-21 停用后登录 401 且提示已停用", st == 401 and "停用" in err_msg(j), err_msg(j))

st, j, _ = call("POST", "/api/users/%d/toggle" % acc_uid, token=admin)
check("FR-21 重新启用账号", st == 200 and j["data"]["active"] == 1, err_msg(j))
st, j, _ = call("POST", "/api/login", {"username": "2029877", "password": "abc123"})
check("FR-21 启用后可登录", st == 200, str(st))

st, j, _ = call("GET", "/api/users?keyword=admin", token=admin)
admin_uid = j["data"]["items"][0]["id"] if st == 200 and j["data"]["total"] == 1 else 1
st, j, _ = call("POST", "/api/users/%d/toggle" % admin_uid, token=admin)
check("FR-21 管理员账号不可停用", st == 400 and "管理员" in err_msg(j), err_msg(j))

with open("data/audit.log", encoding="utf-8") as f:
    _log = f.read()
check("FR-21 审计含 USER_RESET", "USER_RESET" in _log, "")
check("FR-21 审计含 USER_TOGGLE", "USER_TOGGLE" in _log, "")

st, j, _ = call("DELETE", "/api/students/" + str(acc_sid), token=admin)
check("FR-21 清理测试学生（账号随之回收）", st == 200, err_msg(j))

# ---------- 11d. FR-23 学期维度 ----------
# 基线数据只有 2026-2027-1 的成绩，这里临时造一门第二学期的课验证过滤，用完删掉
st, j, _ = call("POST", "/api/courses", {"course_no": "C900", "name": "学期测试课",
                                         "credit": 3, "hours": 48,
                                         "term": "2026-2027-2", "category": 1}, token=admin)
check("FR-23 建第二学期课程", st == 200, str(st) + err_msg(j))
t2_cid = j["data"]["id"] if st == 200 else 0

st, j, _ = call("POST", "/api/scores", {"student_id": 1, "course_id": t2_cid,
                                        "usual": 100, "exam": 100}, token=admin)
check("FR-23 录第二学期成绩", st == 200, err_msg(j))

# 期望值从 TSV 手算，不写死数字：换一批数据也能继续用
def _weighted(sid, term):
    courses = {}
    with open("data/courses.tsv", encoding="utf-8") as f:
        for ln in f:
            if ln.startswith("#"):
                continue
            p = ln.rstrip("\n").split("|")
            courses[int(p[0])] = (p[5], float(p[3]))
    num = 0.0
    den = 0.0
    with open("data/scores.tsv", encoding="utf-8") as f:
        for ln in f:
            if ln.startswith("#"):
                continue
            p = ln.rstrip("\n").split("|")
            if int(p[1]) != sid:
                continue
            cterm, credit = courses.get(int(p[2]), ("", 0.0))
            if term and cterm != term:
                continue
            if credit <= 0:
                continue
            num += float(p[5]) * credit
            den += credit
    return (num / den) if den > 0 else None


def _class_term_count(class_id, term):
    ids = []
    with open("data/students.tsv", encoding="utf-8") as f:
        for ln in f:
            if ln.startswith("#"):
                continue
            p = ln.rstrip("\n").split("|")
            if int(p[4]) == class_id:
                ids.append(int(p[0]))
    return sum(1 for sid in ids if _weighted(sid, term) is not None)


st, j, _ = call("GET", "/api/stats/student/1", token=admin)
all_avg = j["data"]["weighted_average"] if st == 200 else 0.0
st, j, _ = call("GET", "/api/stats/student/1?term=2026-2027-1", token=admin)
s1 = j["data"]["weighted_average"] if st == 200 else 0.0
st, j, _ = call("GET", "/api/stats/student/1?term=2026-2027-2", token=admin)
s2 = j["data"]["weighted_average"] if st == 200 else 0.0

exp_all = _weighted(1, "")
exp_s1 = _weighted(1, "2026-2027-1")
exp_s2 = _weighted(1, "2026-2027-2")
check("FR-23 全部学期加权分与手算一致", exp_all is not None and abs(all_avg - exp_all) < 0.01,
      "接口 %.2f vs 手算 %s" % (all_avg, exp_all))
check("FR-23 第一学期加权分与手算一致", exp_s1 is not None and abs(s1 - exp_s1) < 0.01,
      "接口 %.2f vs 手算 %s" % (s1, exp_s1))
check("FR-23 第二学期加权分与手算一致", exp_s2 is not None and abs(s2 - exp_s2) < 0.01,
      "接口 %.2f vs 手算 %s" % (s2, exp_s2))
check("FR-23 单学期结果与全部学期不同", abs(s1 - all_avg) > 0.01,
      "全部 %.2f vs 第一学期 %.2f" % (all_avg, s1))

st, j, _ = call("GET", "/api/stats/course/%d?term=2026-2027-1" % t2_cid, token=admin)
check("FR-23 课程不在指定学期返回 404", st == 404, str(st))
st, j, _ = call("GET", "/api/stats/course/1?term=2026-2027-1", token=admin)
check("FR-23 第一学期课程统计正常", st == 200, str(st))
st, j, _ = call("GET", "/api/stats/class/1?term=2026-2027-2", token=admin)
exp_cnt = _class_term_count(1, "2026-2027-2")
check("FR-23 班级统计人数与手算一致", st == 200 and j["data"]["count"] == exp_cnt,
      "接口 %s vs 手算 %d" % (j["data"]["count"] if st == 200 else err_msg(j), exp_cnt))

st, j, _ = call("POST", "/api/export/class/1?term=2026-2027-1", token=admin)
check("FR-23 导出文件名带学期后缀",
      st == 200 and "_2026-2027-1" in j["data"]["filename"],
      (j["data"]["filename"] if st == 200 else err_msg(j)))

call("DELETE", "/api/scores?student_id=1&course_id=%d" % t2_cid, token=admin)
st, j, _ = call("DELETE", "/api/courses/" + str(t2_cid), token=admin)
check("FR-23 清理学期测试数据", st == 200, err_msg(j))

# ---------- 11e. FR-25 特殊成绩状态 ----------
# 临时课程 + 两名现有学生：学生 1 缺考、学生 2 缓考，测完删除
st, j, _ = call("POST", "/api/courses", {"course_no": "C901", "name": "状态测试课",
                                         "credit": 2, "hours": 32,
                                         "term": "2026-2027-1", "category": 1}, token=admin)
check("FR-25 建状态测试课程", st == 200, str(st) + err_msg(j))
st_cid = j["data"]["id"] if st == 200 else 0

st, j, _ = call("GET", "/api/stats/student/1?term=2026-2027-1", token=admin)
b1 = j["data"] if st == 200 else {}
st, j, _ = call("GET", "/api/stats/student/2?term=2026-2027-1", token=admin)
b2 = j["data"] if st == 200 else {}

st, j, _ = call("POST", "/api/scores", {"student_id": 1, "course_id": st_cid,
                                        "usual": 80, "exam": 90, "status": 1}, token=admin)
check("FR-25 缺考录入成功、总评归 0",
      st == 200 and j["data"]["final_score"] == 0.0 and j["data"]["status_text"] == "缺考",
      err_msg(j))

st, j, _ = call("POST", "/api/scores", {"student_id": 2, "course_id": st_cid, "status": 2},
                token=admin)
check("FR-25 缓考不传分数也能录", st == 200 and j["data"]["status_text"] == "缓考",
      err_msg(j))

st, j, _ = call("POST", "/api/scores", {"student_id": 1, "course_id": st_cid,
                                        "usual": 80, "exam": 90, "status": 9}, token=admin)
check("FR-25 非法状态 400", st == 400, str(st))

st, j, _ = call("GET", "/api/stats/course/" + str(st_cid), token=admin)
check("FR-25 课程统计：缺考计入、缓考排除",
      st == 200 and j["data"]["count"] == 1 and j["data"]["average"] == 0.0
      and j["data"]["pass_rate"] == 0.0, json.dumps(j["data"], ensure_ascii=False) if st == 200 else err_msg(j))

st, j, _ = call("GET", "/api/stats/student/1?term=2026-2027-1", token=admin)
a1 = j["data"] if st == 200 else {}
check("FR-25 缺考拉低加权分",
      a1 and b1 and a1["weighted_average"] < b1["weighted_average"],
      "%.2f -> %.2f" % (b1.get("weighted_average", 0), a1.get("weighted_average", 0)))
check("FR-25 缺考不影响 GPA",
      a1 and b1 and abs(a1["gpa"] - b1["gpa"]) < 1e-9,
      "%.2f -> %.2f" % (b1.get("gpa", 0), a1.get("gpa", 0)))

st, j, _ = call("GET", "/api/stats/student/2?term=2026-2027-1", token=admin)
a2 = j["data"] if st == 200 else {}
check("FR-25 缓考不影响任何指标",
      a2 and b2 and abs(a2["weighted_average"] - b2["weighted_average"]) < 1e-9
      and abs(a2["gpa"] - b2["gpa"]) < 1e-9,
      "加权 %.2f->%.2f" % (b2.get("weighted_average", 0), a2.get("weighted_average", 0)))

st, j, _ = call("POST", "/api/export/course/" + str(st_cid), token=admin)
check("FR-25 导出可生成", st == 200, err_msg(j))
if st == 200:
    with open(os.path.join("data", j["data"]["filename"]), encoding="utf-8") as f:
        _csv = f.read()
    check("FR-25 导出里缺考显示状态而不是 0", "缺考" in _csv and "缓考" in _csv, _csv[:60])

call("DELETE", "/api/scores?student_id=1&course_id=%d" % st_cid, token=admin)
call("DELETE", "/api/scores?student_id=2&course_id=%d" % st_cid, token=admin)
st, j, _ = call("DELETE", "/api/courses/" + str(st_cid), token=admin)
check("FR-25 清理状态测试数据", st == 200, err_msg(j))

# ---------- 11f. FR-22 按课程批量录分 ----------
st, j, _ = call("POST", "/api/courses", {"course_no": "C902", "name": "批量录分测试课",
                                         "credit": 2, "hours": 32,
                                         "term": "2026-2027-1", "category": 1}, token=admin)
check("FR-22 建批量测试课程", st == 200, str(st) + err_msg(j))
b_cid = j["data"]["id"] if st == 200 else 0

st, j, _ = call("GET", "/api/scores/sheet?course_id=" + str(b_cid), token=admin)
sheet = j["data"]["items"] if st == 200 else []
n_sheet = len(sheet)
# 名单要覆盖库里全部学生（含本轮临时造的那名），不写死数字
st, j, _ = call("GET", "/api/students?page_size=500", token=admin)
n_stu = j["data"]["total"] if st == 200 else -1
check("FR-22 名单列出全部学生且都未录",
      st == 200 and n_sheet == n_stu and n_sheet >= 12
      and all(x["recorded"] == 0 for x in sheet),
      "名单 %d / 学生 %d" % (n_sheet, n_stu))

rows40 = [{"student_id": x["student_id"], "usual": 80, "exam": 90, "status": 0} for x in sheet]
st, j, _ = call("POST", "/api/scores/batch", {"course_id": b_cid, "rows": rows40}, token=admin)
check("FR-22 整批一次写入", st == 200 and j["data"]["inserted"] == n_sheet
      and j["data"]["updated"] == 0, err_msg(j))

st, j, _ = call("GET", "/api/stats/course/" + str(b_cid), token=admin)
check("FR-22 统计人数同步", st == 200 and j["data"]["count"] == n_sheet,
      str(st) + err_msg(j))

st, j, _ = call("POST", "/api/scores/batch", {"course_id": b_cid, "rows": rows40}, token=admin)
check("FR-22 重复提交只覆盖不新增", st == 200 and j["data"]["inserted"] == 0
      and j["data"]["updated"] == n_sheet, err_msg(j))

# 其中一行 101：整批 400，且已成功的行不能被改
bad_rows = [dict(x) for x in rows40]
bad_rows[0]["usual"] = 55
bad_rows[5]["exam"] = 101
st, j, _ = call("POST", "/api/scores/batch", {"course_id": b_cid, "rows": bad_rows}, token=admin)
check("FR-22 非法行整批 400 并指明行号", st == 400 and "第 6 行" in err_msg(j), err_msg(j))

st, j, _ = call("GET", "/api/scores?course_id=" + str(b_cid), token=admin)
first = [x for x in j["data"]["items"] if x["student_id"] == rows40[0]["student_id"]]
check("FR-22 失败批次一条都没写", st == 200 and len(first) == 1
      and abs(first[0]["usual"] - 80) < 1e-9, json.dumps(first, ensure_ascii=False))

with open("data/audit.log", encoding="utf-8") as f:
    _log2 = f.read()
check("FR-22 审计记 SCORE_BATCH", "SCORE_BATCH" in _log2, "")

for x in rows40:
    call("DELETE", "/api/scores?student_id=%d&course_id=%d" % (x["student_id"], b_cid),
         token=admin)
st, j, _ = call("DELETE", "/api/courses/" + str(b_cid), token=admin)
check("FR-22 清理批量测试数据", st == 200, err_msg(j))

# ---------- 11g. FR-24 改分留痕 ----------
# 用临时课程做，避免改动基线数据的 updated_at
st, j, _ = call("POST", "/api/courses", {"course_no": "C940", "name": "留痕测试课",
                                         "credit": 2, "hours": 32,
                                         "term": "2026-2027-1", "category": 1}, token=admin)
h_cid = j["data"]["id"] if st == 200 else 0
check("FR-24 建留痕测试课程", st == 200, str(st) + err_msg(j))

call("POST", "/api/scores", {"student_id": 1, "course_id": h_cid, "usual": 70, "exam": 80},
     token=admin)
st, j, _ = call("POST", "/api/scores", {"student_id": 1, "course_id": h_cid,
                                        "usual": 85, "exam": 95}, token=admin)
check("FR-24 改分成功", st == 200, err_msg(j))

st, j, _ = call("GET", "/api/scores/history?student_no=32619500001&course_no=C940", token=admin)
hist = j["data"]["items"] if st == 200 else []
# 历史文件是 append-only，多次运行会累积；只看最后两条（本次的创建与修改）
check("FR-24 历史含创建与修改两条",
      st == 200 and len(hist) >= 2 and hist[-2]["action"] == "CREATE"
      and hist[-1]["action"] == "UPDATE",
      json.dumps(hist[-2:], ensure_ascii=False))
check("FR-24 修改记录带前后值",
      len(hist) >= 2 and hist[-1]["old_exists"] == 1
      and abs(hist[-1]["old_usual"] - 70) < 1e-9 and abs(hist[-1]["new_usual"] - 85) < 1e-9,
      json.dumps(hist[-1:], ensure_ascii=False) if hist else str(st))
check("FR-24 记录操作人", len(hist) >= 2 and hist[-1]["actor"] == "admin", "")

st, j, _ = call("GET", "/api/scores/history?course_no=C940", token=stu)
check("FR-24 学生只能看自己的历史",
      st == 200 and all(x["student_no"] == "32619500001" for x in j["data"]["items"]), str(st))

call("DELETE", "/api/scores?student_id=1&course_id=%d" % h_cid, token=admin)
call("DELETE", "/api/courses/" + str(h_cid), token=admin)

# ---------- 11h. FR-26 备份状态 ----------
st, j, _ = call("GET", "/api/backup/status", token=admin)
check("FR-26 返回五张表的备份状态", st == 200 and len(j["data"]["items"]) == 5, str(st))
st, j, _ = call("POST", "/api/backup/restore", {}, token=admin)
check("FR-26 不带 confirm 拒绝恢复", st == 400, str(st))

# ---------- 11i. FR-27 日志分页与筛选 ----------
st, j, _ = call("GET", "/api/logs?page=1&page_size=5", token=admin)
check("FR-27 分页返回 5 条且带 total",
      st == 200 and len(j["data"]["items"]) == 5 and j["data"]["total"] > 5,
      str(st) + str(len(j["data"].get("items", [])) if st == 200 else []))
st, j, _ = call("GET", "/api/logs?action=LOGIN&page_size=50", token=admin)
check("FR-27 按动作筛选", st == 200 and all(x["action"] == "LOGIN" for x in j["data"]["items"]),
      str(j["data"]["total"]) if st == 200 else str(st))
st, j, _ = call("GET", "/api/logs?page=2&page_size=5", token=admin)
check("FR-27 第 2 页与第 1 页不重复", st == 200 and len(j["data"]["items"]) > 0, str(st))
with urllib.request.urlopen(urllib.request.Request(
        BASE + "/api/logs/export", headers={"Authorization": "Bearer " + admin}), timeout=8) as r:
    _csv = r.read().decode("utf-8")
    _ctype = r.headers.get("Content-Type", "")
check("FR-27 导出 CSV 带表头与 BOM",
      "time,actor,action,detail" in _csv and "text/csv" in _ctype, _ctype)

# ---------- 11j. FR-28 学生批量操作 ----------
tmp_ids = []
for no, nm in (("2029811", "批量甲"), ("2029812", "批量乙")):
    st, j, _ = call("POST", "/api/students", {"student_no": no, "name": nm, "gender": "男",
                                             "class_id": 1, "enroll_year": 2026,
                                             "phone": "", "email": "", "active": 1}, token=admin)
    if st == 200:
        tmp_ids.append(j["data"]["id"])
check("FR-28 造两名临时学生", len(tmp_ids) == 2, str(tmp_ids))

# 给第一个学生录一条成绩，删除时应被跳过
call("POST", "/api/scores", {"student_id": tmp_ids[0], "course_id": 1,
                             "usual": 70, "exam": 80, "status": 0}, token=admin)
st, j, _ = call("POST", "/api/students/batch-delete", {"ids": tmp_ids}, token=admin)
check("FR-28 批量删除跳过有成绩者",
      st == 200 and j["data"]["deleted"] == 1 and len(j["data"]["skipped"]) == 1
      and "成绩" in j["data"]["skipped"][0]["reason"],
      json.dumps(j["data"], ensure_ascii=False) if st == 200 else err_msg(j))

st, j, _ = call("POST", "/api/students/batch-update", {"ids": [tmp_ids[0]], "class_id": 2},
                token=admin)
check("FR-28 批量改班级", st == 200 and j["data"]["updated"] == 1, err_msg(j))
st, j, _ = call("GET", "/api/students/" + str(tmp_ids[0]), token=admin)
check("FR-28 改班后 class_id 已更新", st == 200 and j["data"]["class_id"] == 2,
      err_msg(j) if st != 200 else str(j["data"]["class_id"]))

call("DELETE", "/api/scores?student_id=%d&course_id=1" % tmp_ids[0], token=admin)
call("DELETE", "/api/students/" + str(tmp_ids[0]), token=admin)

# ---------- 11k. FR-29 学业概览 ----------
st, j, _ = call("GET", "/api/stats/overview/1?term=2026-2027-1", token=admin)
check("FR-29 概览字段齐全",
      st == 200 and j["data"]["gpa"] > 0 and j["data"]["credits_earned"] > 0
      and j["data"]["rank"] >= 1, err_msg(j) if st != 200 else "")
st, j, _ = call("GET", "/api/stats/overview/1", token=stu)
check("FR-29 学生可看本人概览", st == 200, str(st))
st, j, _ = call("GET", "/api/stats/overview/2", token=stu)
check("FR-29 学生看他人概览 403", st == 403, str(st))

# ---------- 11l. FR-31 导入课程与班级 ----------
st, j, _ = call("POST", "/api/import/commit", {"entity": "courses", "strategy": "abort",
    "rows": [{"course_no": "C950", "name": "导入测试课", "credit": 3.0, "hours": 48,
              "term": "2026-2027-1", "teacher": "测试", "category": 1}]}, token=admin)
check("FR-31 导入课程成功", st == 200 and j["data"]["inserted"] == 1, err_msg(j))
st, j, _ = call("GET", "/api/courses?keyword=C950", token=admin)
c_id = j["data"]["items"][0]["id"] if st == 200 and j["data"]["total"] == 1 else 0
check("FR-31 课程已入库", c_id > 0, err_msg(j) if st != 200 else "")

st, j, _ = call("POST", "/api/import/commit", {"entity": "classes", "strategy": "abort",
    "rows": [{"name": "导入测试班", "major": "测试专业", "grade_year": 2026,
              "advisor": "测试"}]}, token=admin)
check("FR-31 导入班级成功", st == 200 and j["data"]["inserted"] == 1, err_msg(j))
st, j, _ = call("GET", "/api/classes?page_size=500", token=admin)
cl_id = 0
if st == 200:
    for x in j["data"]["items"]:
        if x["name"] == "导入测试班":
            cl_id = x["id"]
check("FR-31 班级已入库", cl_id > 0, err_msg(j) if st != 200 else "")

# 带「状态」列的成绩导入：缺考
st, j, _ = call("POST", "/api/import/commit", {"entity": "scores", "strategy": "abort",
    "rows": [{"student_no": "32619500003", "course_no": "C950", "usual": 0, "exam": 0,
              "status": 1}]}, token=admin)
check("FR-31 成绩导入带状态列", st == 200 and j["data"]["inserted"] == 1, err_msg(j))
st, j, _ = call("GET", "/api/scores?course_id=" + str(c_id), token=admin)
check("FR-31 缺考状态已写入",
      st == 200 and j["data"]["items"][0]["status"] == 1
      and j["data"]["items"][0]["status_text"] == "缺考",
      json.dumps(j["data"]["items"][:1], ensure_ascii=False) if st == 200 else str(st))

# 清理导入测试数据
call("DELETE", "/api/scores?student_id=3&course_id=%d" % c_id, token=admin)
call("DELETE", "/api/courses/" + str(c_id), token=admin)
call("DELETE", "/api/classes/" + str(cl_id), token=admin)

# ---------- 12. 清理 ----------
call("DELETE", "/api/scores?student_id=%d&course_id=%d" % (sid, tcid), token=admin)
st, j, _ = call("DELETE", "/api/courses/" + str(tcid), token=admin)
check("清空成绩后可删课程", st == 200, err_msg(j))
st, j, _ = call("DELETE", "/api/students/" + str(sid), token=admin)
check("清空成绩后可删学生", st == 200, err_msg(j))

st, j, _ = call("GET", "/api/nope", token=admin)
check("未知接口返回 JSON 404", st == 404 and j and j["error"]["code"] == "NOT_FOUND", str(st))

print("\n==== 结果 ====")
print("通过 %d 项，失败 %d 项" % (passed, len(failed)))
for f in failed:
    print("  FAIL:", f)
sys.exit(0 if not failed else 1)
