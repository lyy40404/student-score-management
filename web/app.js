'use strict';

/* ==========================================================================
   学生成绩管理系统 · Web 前端
   --------------------------------------------------------------------------
   原生 JS，不引框架、不打包。所有来自服务端的文本一律用 textContent 写入，
   只有静态结构才用 innerHTML —— 学生姓名等字段是用户可控输入，防 XSS。
   全程不使用 alert / confirm / prompt。
   ========================================================================== */

/* ---------- 全局状态 ---------- */

var state = {
  token: '',
  user: null,
  view: '',
  students: { page: 1, keyword: '', classId: 0, sort: 'no' },
  classes: { page: 1, keyword: '' },
  courses: { page: 1, keyword: '', term: '', sort: 'no' },
  scores: { mode: 'student', studentId: 0, courseId: 0, sheetCourseId: 0 },
  stats: { tab: 'course', courseId: 0, classId: 0, studentId: 0, term: '' },
  exports: { term: '' },
  accounts: { page: 1, keyword: '' },
  teacherStudents: { page: 1, keyword: '' }
};

var PAGE_SIZE = 15;
var SESSION_KEY = 'score_system_session';

var NAV_ADMIN = [
  { view: 'students', icon: '学', text: '学生管理' },
  { view: 'classes', icon: '班', text: '班级管理' },
  { view: 'courses', icon: '课', text: '课程管理' },
  { view: 'scores', icon: '成', text: '成绩管理' },
  { view: 'accounts', icon: '号', text: '账号管理' },
  { view: 'import', icon: '入', text: '快速导入' },
  { view: 'stats', icon: '统', text: '统计报表' },
  { view: 'exports', icon: '导', text: '报表导出' },
  { view: 'logs', icon: '志', text: '系统日志' },
  { view: 'backup', icon: '备', text: '备份恢复' },
  { view: 'password', icon: '密', text: '修改口令' }
];

var NAV_STUDENT = [
  { view: 'myinfo', icon: '我', text: '我的信息' },
  { view: 'myscores', icon: '绩', text: '我的成绩' },
  { view: 'mystats', icon: '统', text: '我的统计' },
  { view: 'password', icon: '密', text: '修改口令' }
];

var NAV_TEACHER = [
  { view: 'teacher', icon: '教', text: '教师工作台' },
  { view: 'scores', icon: '成', text: '成绩管理' },
  { view: 'teacherstudents', icon: '生', text: '学生信息' },
  { view: 'password', icon: '密', text: '修改口令' }
];

/* ---------- DOM 工具 ---------- */

function el(tag, opts, children) {
  var node = document.createElement(tag);
  var o = opts || {};
  if (o.class) { node.className = o.class; }
  if (o.text !== undefined) { node.textContent = o.text; }
  if (o.html !== undefined) { node.innerHTML = o.html; }
  if (o.attrs) {
    Object.keys(o.attrs).forEach(function (k) { node.setAttribute(k, o.attrs[k]); });
  }
  if (o.on) {
    Object.keys(o.on).forEach(function (k) { node.addEventListener(k, o.on[k]); });
  }
  (children || []).forEach(function (c) { if (c) { node.appendChild(c); } });
  return node;
}

function clear(node) {
  while (node.firstChild) { node.removeChild(node.firstChild); }
}

function fmt1(v) { return (typeof v === 'number') ? v.toFixed(1) : '—'; }
function fmt2(v) { return (typeof v === 'number') ? v.toFixed(2) : '—'; }

/* ---------- API ---------- */

function ApiError(message, code, status) {
  this.name = 'ApiError';
  this.message = message || '操作失败';
  this.code = code || 'UNKNOWN';
  this.status = status || 0;
  this.errors = null;                     /* 批量导入等接口会带明细 */
}
ApiError.prototype = Object.create(Error.prototype);
ApiError.prototype.constructor = ApiError;

function api(path, opts) {
  var o = opts || {};
  var headers = {};
  var init = { method: o.method || 'GET', headers: headers };

  if (o.body !== undefined) {
    headers['Content-Type'] = 'application/json';
    init.body = JSON.stringify(o.body);
  }
  if (state.token) {
    headers['Authorization'] = 'Bearer ' + state.token;
  }

  return fetch(path, init).then(function (res) {
    return res.json().catch(function () {
      throw new ApiError('服务端返回了无法解析的内容（HTTP ' + res.status + '）', 'BAD_RESPONSE', res.status);
    }).then(function (json) {
      if (!json || json.ok !== true) {
        var err = (json && json.error) || {};
        if (res.status === 401 && path !== '/api/login') {
          handleSessionLost();
        }
        var ex = new ApiError(err.message || ('请求失败（HTTP ' + res.status + '）'),
          err.code || 'UNKNOWN', res.status);
        if (err.errors) { ex.errors = err.errors; }
        throw ex;
      }
      return json.data;
    });
  }, function () {
    throw new ApiError('网络连接失败，请确认程序仍在运行、端口未被防火墙拦截', 'NETWORK', 0);
  });
}

/* ---------- Toast ---------- */

function toast(message, type) {
  var root = document.getElementById('toast-root');
  var node = el('div', { class: 'toast ' + (type === 'ok' ? 'ok' : 'error') });
  var text = el('div', { class: 'toast-text', text: message });
  var close = el('button', {
    class: 'toast-close', text: '✕', attrs: { type: 'button', 'aria-label': '关闭提示' },
    on: { click: function () { remove(); } }
  });

  function remove() {
    if (node.parentNode) { node.parentNode.removeChild(node); }
  }

  node.appendChild(text);
  node.appendChild(close);
  root.appendChild(node);

  /* 成功 3 秒自动消失；失败 5 秒后也自动消失，但保留手动关闭按钮，
     避免提示堆积挡住表格（规格 §3.6 要求失败需可手动关闭） */
  setTimeout(remove, type === 'ok' ? 3000 : 5000);
}

function showError(err) {
  var msg = (err && err.message) ? err.message : '操作失败';
  toast(msg, 'error');
}

/* ---------- 弹窗 ---------- */

function openModal(options) {
  var root = document.getElementById('modal-root');
  var lastFocus = document.activeElement;
  var overlay = el('div', { class: 'modal-overlay' });
  var modal = el('div', { class: 'modal' + (options.wide ? ' wide' : '') });
  var body = el('div', { class: 'modal-body' });
  var foot = el('div', { class: 'modal-foot' });
  var closed = false;

  modal.setAttribute('role', 'dialog');
  modal.setAttribute('aria-modal', 'true');
  modal.appendChild(el('div', { class: 'modal-head' }, [
    el('h3', { class: 'modal-title', text: options.title || '' }),
    el('button', {
      class: 'modal-close', text: '✕', attrs: { type: 'button', 'aria-label': '关闭' },
      on: { click: function () { close(); } }
    })
  ]));

  if (typeof options.body === 'string') {
    body.innerHTML = options.body;          /* 仅接受调用方传入的静态结构 */
  } else if (options.body) {
    body.appendChild(options.body);
  }
  modal.appendChild(body);

  (options.buttons || []).forEach(function (b) {
    var btnNode = el('button', {
      class: 'btn ' + (b.class || ''),
      text: b.text,
      attrs: { type: 'button' },
      on: { click: function () { b.onClick(close, b.el); } }
    });
    b.el = btnNode;                        /* 让调用方拿到按钮，便于置「处理中…」 */
    foot.appendChild(btnNode);
  });
  modal.appendChild(foot);
  overlay.appendChild(modal);

  function onKey(e) {
    if (e.key === 'Escape') {
      e.preventDefault();
      close();
    }
  }

  function close() {
    if (closed) { return; }
    closed = true;
    document.removeEventListener('keydown', onKey);
    if (overlay.parentNode) { overlay.parentNode.removeChild(overlay); }
    if (lastFocus && lastFocus.focus) { lastFocus.focus(); }
  }

  overlay.addEventListener('mousedown', function (e) {
    if (e.target === overlay) { close(); }
  });
  document.addEventListener('keydown', onKey);
  root.appendChild(overlay);

  var first = modal.querySelector('input, select, textarea, button');
  if (first) { first.focus(); }

  return { close: close, body: body, foot: foot, modal: modal };
}

/* 删除类操作的二次确认，文案写明后果 */
function confirmDelete(title, message, onConfirm) {
  var m = openModal({
    title: title,
    wide: true,
    body: el('p', { class: 'muted', text: message }),
    buttons: [
      { text: '取消', class: '', onClick: function (close) { close(); } },
      {
        text: '确认删除', class: 'btn-danger',
        onClick: function (close, btn) {
          btn.disabled = true;
          btn.textContent = '处理中…';
          Promise.resolve(onConfirm()).then(function () {
            close();
            toast('已删除', 'ok');
          }).catch(function (err) {
            btn.disabled = false;
            btn.textContent = '确认删除';
            showError(err);
          });
        }
      }
    ]
  });
  return m;
}

/* ---------- 会话 ---------- */

function saveSession() {
  try {
    sessionStorage.setItem(SESSION_KEY, JSON.stringify({ token: state.token, user: state.user }));
  } catch (e) { /* 隐私模式下可能不可写，忽略即可 */ }
}

function loadSession() {
  try {
    var raw = sessionStorage.getItem(SESSION_KEY);
    if (!raw) { return false; }
    var obj = JSON.parse(raw);
    if (!obj || !obj.token || !obj.user) { return false; }
    state.token = obj.token;
    state.user = obj.user;
    return true;
  } catch (e) {
    return false;
  }
}

function clearSession() {
  state.token = '';
  state.user = null;
  try { sessionStorage.removeItem(SESSION_KEY); } catch (e) { /* 忽略 */ }
}

function handleSessionLost() {
  if (!state.token) { return; }
  clearSession();
  showLogin();
  toast('登录状态已失效，请重新登录', 'error');
}

function isAdmin() {
  return state.user && state.user.role === 1;
}

function isTeacher() {
  return state.user && state.user.role === 3;
}

/* ---------- 登录页 / 主界面切换 ---------- */

function showLogin() {
  document.getElementById('app-view').classList.add('hidden');
  document.getElementById('login-view').classList.remove('hidden');
  var u = document.getElementById('login-username');
  if (u) { u.focus(); }
}

function showApp() {
  document.getElementById('login-view').classList.add('hidden');
  document.getElementById('app-view').classList.remove('hidden');
  document.getElementById('current-user').textContent =
    (state.user.username || '') + (isAdmin() ? '（管理员）' : isTeacher() ? '（教师）' : '（学生）');
  renderSidebar();
  navigate(isAdmin() ? 'students' : isTeacher() ? 'teacher' : 'myinfo');
}

/* ---------- 导航 ---------- */

function renderSidebar() {
  var nav = document.getElementById('sidebar');
  var items = isAdmin() ? NAV_ADMIN : isTeacher() ? NAV_TEACHER : NAV_STUDENT;

  clear(nav);
  items.forEach(function (item) {
    var btn = el('button', {
      class: 'nav-item' + (state.view === item.view ? ' active' : ''),
      attrs: { type: 'button', 'data-view': item.view },
      on: { click: function () { navigate(item.view); } }
    }, [
      el('span', { class: 'nav-icon', text: item.icon }),
      el('span', { class: 'nav-text', text: item.text })
    ]);
    nav.appendChild(btn);
  });
}

function navigate(view) {
  state.view = view;
  renderSidebar();
  var content = document.getElementById('content');
  clear(content);

  var routes = {
    students: renderStudents,
    classes: renderClasses,
    courses: renderCourses,
    scores: renderScores,
    accounts: renderAccounts,
    import: renderImport,
    stats: renderStats,
    exports: renderExports,
    logs: renderLogs,
    backup: renderBackup,
    password: renderPassword,
    myinfo: renderMyInfo,
    myscores: renderMyScores,
    mystats: renderMyStats,
    teacher: renderTeacher,
    teacherstudents: renderTeacherStudents
  };
  var fn = routes[view];
  if (fn) { fn(content); }
  content.focus();
}

/* ---------- 通用组件 ---------- */

function pageHead(title, desc, actions) {
  var head = el('div', { class: 'page-head' }, [
    el('div', {}, [
      el('h2', { class: 'page-title', text: title }),
      desc ? el('p', { class: 'page-desc', text: desc }) : null
    ])
  ]);
  if (actions && actions.length) {
    var right = el('div', { class: 'spacer' });
    right.style.marginLeft = 'auto';
    actions.forEach(function (a) { right.appendChild(a); });
    head.appendChild(right);
  }
  return head;
}

/*
 * 建表。columns: [{label, cls, sortKey, render(row)}]
 * opts.onSort(key) 存在时表头可点，opts.sortKey 决定 ▲▼。
 */
function buildTable(columns, rows, opts) {
  var o = opts || {};
  var table = el('table', { class: 'data' });
  var thead = el('thead');
  var tr = el('tr');

  columns.forEach(function (col) {
    var th = el('th', { class: (col.cls || '') + (col.sortKey ? ' sortable' : '') });
    th.appendChild(document.createTextNode(col.label || ''));
    if (col.sortKey) {
      var mark = (o.sortKey === col.sortKey) ? (o.sortDesc ? '▼' : '▲') : '';
      th.appendChild(el('span', { class: 'sort-mark', text: mark }));
      th.addEventListener('click', function () {
        if (o.onSort) { o.onSort(col.sortKey); }
      });
    }
    tr.appendChild(th);
  });
  thead.appendChild(tr);
  table.appendChild(thead);

  var tbody = el('tbody');
  if (!rows.length) {
    var emptyTr = el('tr');
    var td = el('td', { class: 'empty-cell', text: '暂无数据' });
    td.colSpan = columns.length;
    emptyTr.appendChild(td);
    tbody.appendChild(emptyTr);
  } else {
    rows.forEach(function (row) {
      var r = el('tr');
      columns.forEach(function (col) {
        var td = el('td', { class: col.cls || '' });
        var v = col.render ? col.render(row) : row;
        if (v === null || v === undefined) {
          td.textContent = '—';
        } else if (typeof v === 'object' && v.nodeType) {
          td.appendChild(v);
        } else {
          td.textContent = String(v);
        }
        r.appendChild(td);
      });
      tbody.appendChild(r);
    });
  }
  table.appendChild(tbody);
  return table;
}

function pager(total, page, onChange) {
  var pages = Math.max(1, Math.ceil(total / PAGE_SIZE));
  var wrap = el('div', { class: 'pagination' }, [
    el('button', {
      class: 'btn btn-sm', text: '上一页', attrs: { type: 'button' },
      on: { click: function () { if (page > 1) { onChange(page - 1); } } }
    }),
    el('span', { class: 'page-info', text: '共 ' + total + ' 条 / 第 ' + page + ' 页，共 ' + pages + ' 页' }),
    el('button', {
      class: 'btn btn-sm', text: '下一页', attrs: { type: 'button' },
      on: { click: function () { if (page < pages) { onChange(page + 1); } } }
    })
  ]);
  if (page <= 1) { wrap.children[0].disabled = true; }
  if (page >= pages) { wrap.children[2].disabled = true; }
  return wrap;
}

function fieldWrap(labelText, input, required) {
  var label = el('span', { class: 'field-label' }, [document.createTextNode(labelText)]);
  if (required) { label.appendChild(el('i', { class: 'req', text: '*' })); }
  var err = el('em', { class: 'field-error' });
  var wrap = el('label', { class: 'field' }, [label, input, err]);
  return { wrap: wrap, err: err, input: input };
}

function setFieldError(f, msg) {
  f.err.textContent = msg || '';
  if (msg) { f.input.classList.add('invalid'); } else { f.input.classList.remove('invalid'); }
}

function inputEl(type, value, attrs) {
  var node = el('input', { attrs: Object.assign({ type: type }, attrs || {}) });
  node.value = (value === undefined || value === null) ? '' : value;
  return node;
}

function selectEl(options, value, attrs) {
  var sel = el('select', { attrs: attrs || {} });
  options.forEach(function (opt) {
    var o = el('option', { text: opt.text });
    o.value = String(opt.value);
    if (String(opt.value) === String(value)) { o.selected = true; }
    sel.appendChild(o);
  });
  return sel;
}

/* FR-25 状态选项，单人弹窗与表格式录入共用 */
var SCORE_STATUS_OPTIONS = [
  { value: 0, text: '正常' },
  { value: 1, text: '缺考' },
  { value: 2, text: '缓考' },
  { value: 3, text: '免修' },
  { value: 4, text: '违纪' }
];

/* FR-25：非正常状态没有分数可显示，单元格直接写状态文字 */
function scoreTotalText(r) {
  if (r && r.status && r.status !== 0) {
    return r.status_text || '—';
  }
  return fmt1(r.final_score);
}

function tagFor(text) {
  var map = { '优秀': 'tag-green', '良好': 'tag-blue', '中等': 'tag-orange', '及格': 'tag-gray', '不及格': 'tag-red' };
  return el('span', { class: 'tag ' + (map[text] || 'tag-gray'), text: text });
}

/* 下拉框要拿到全部数据，这里显式请求较大的 page_size（服务端上限 500） */
function fetchAll(path) {
  return api(path + (path.indexOf('?') >= 0 ? '&' : '?') + 'page=1&page_size=500');
}

/* ==========================================================================
   账号管理（FR-21）
   ========================================================================== */

function resetDialog(row, reload) {
  var pwd = inputEl('text', '123456', { placeholder: '至少 6 位', autocomplete: 'off' });
  var f = fieldWrap('新口令', pwd, true);

  openModal({
    title: '重置口令',
    body: el('div', {}, [
      el('p', {
        class: 'muted',
        text: '重置 ' + row.username + ' 的登录口令。旧口令立即失效，该账号已登录的会话也会作废。'
      }),
      f.wrap
    ]),
    buttons: [
      { text: '取消', onClick: function (close) { close(); } },
      {
        text: '确认重置', class: 'btn-primary',
        onClick: function (close, btn) {
          var v = pwd.value.trim();

          if (v.length < 6) {
            setFieldError(f, '口令至少 6 位');
            return;
          }
          setFieldError(f, '');
          btn.disabled = true;
          btn.textContent = '处理中…';
          api('/api/users/' + row.id + '/reset', { method: 'POST', body: { password: v } })
            .then(function (d) {
              close();
              toast('口令已重置为 ' + d.password, 'ok');
              if (reload) { reload(); }
            })
            .catch(function (err) {
              btn.disabled = false;
              btn.textContent = '确认重置';
              showError(err);
            });
        }
      }
    ]
  });
}

function toggleAccount(row, reload) {
  var turningOff = row.active === 1;

  if (!turningOff) {
    api('/api/users/' + row.id + '/toggle', { method: 'POST' })
      .then(function (d) {
        toast('已启用 ' + d.username, 'ok');
        if (reload) { reload(); }
      })
      .catch(showError);
    return;
  }

  openModal({
    title: '停用账号',
    body: el('p', {
      class: 'muted',
      text: '停用后 ' + row.username + ' 无法登录，已录入的成绩不受影响，随时可以重新启用。'
    }),
    buttons: [
      { text: '取消', onClick: function (close) { close(); } },
      {
        text: '确认停用', class: 'btn-danger',
        onClick: function (close, btn) {
          btn.disabled = true;
          btn.textContent = '处理中…';
          api('/api/users/' + row.id + '/toggle', { method: 'POST' })
            .then(function () {
              close();
              toast('已停用', 'ok');
              if (reload) { reload(); }
            })
            .catch(function (err) {
              btn.disabled = false;
              btn.textContent = '确认停用';
              showError(err);
            });
        }
      }
    ]
  });
}

function renderAccounts(root) {
  var refreshBtn = el('button', {
    class: 'btn', text: '刷新', attrs: { type: 'button' },
    on: { click: function () { load(); } }
  });
  root.appendChild(pageHead('账号管理',
    '学生账号随学生记录自动开通与回收；这里只做重置口令和临时停用', [refreshBtn]));

  var search = inputEl('search', state.accounts.keyword, { placeholder: '搜索用户名，回车确认' });
  var clearBtn = el('button', {
    class: 'btn btn-sm', text: '清空', attrs: { type: 'button' },
    on: {
      click: function () {
        search.value = '';
        state.accounts.keyword = '';
        state.accounts.page = 1;
        load();
      }
    }
  });

  search.addEventListener('keydown', function (e) {
    if (e.key === 'Enter') {
      e.preventDefault();
      state.accounts.keyword = search.value.trim();
      state.accounts.page = 1;
      load();
    }
  });
  root.appendChild(el('div', { class: 'toolbar' }, [search, clearBtn]));

  var holder = el('div');
  root.appendChild(holder);

  function load() {
    clear(holder);
    holder.appendChild(el('div', { class: 'table-wrap' }, [
      el('table', { class: 'data' }, [
        el('thead', {}, [el('tr', {}, [el('th', { text: '加载中…' })])])
      ])
    ]));

    var q = '/api/users?keyword=' + encodeURIComponent(state.accounts.keyword) +
      '&page=' + state.accounts.page;

    api(q).then(function (d) {
      clear(holder);
      var cols = [
        { label: '用户名', cls: 'mono', render: function (r) { return r.username; } },
        { label: '姓名', render: function (r) { return r.student_name || '—'; } },
        { label: '班级', render: function (r) { return r.class_name || '—'; } },
        {
          label: '角色', render: function (r) {
            return r.role === 1
              ? el('span', { class: 'tag tag-blue', text: '管理员' })
              : r.role === 3
                ? el('span', { class: 'tag tag-blue', text: '教师' })
                : el('span', { class: 'tag tag-gray', text: '学生' });
          }
        },
        {
          label: '状态', render: function (r) {
            return r.active === 1
              ? el('span', { class: 'tag tag-green', text: '正常' })
              : el('span', { class: 'tag tag-red', text: '已停用' });
          }
        },
        {
          label: '操作', cls: 'actions', render: function (r) {
            if (r.role === 1) {
              return el('span', { class: 'muted', text: '管理员账号不可停用' });
            }
            return el('span', {}, [
              el('button', {
                class: 'link-btn', text: '重置口令', attrs: { type: 'button' },
                on: { click: function () { resetDialog(r, load); } }
              }),
              el('button', {
                class: 'link-btn' + (r.active === 1 ? ' danger' : ''),
                text: r.active === 1 ? '停用' : '启用',
                attrs: { type: 'button' },
                on: { click: function () { toggleAccount(r, load); } }
              })
            ]);
          }
        }
      ];

      holder.appendChild(el('div', { class: 'table-wrap' }, [
        buildTable(cols, d.items, {})
      ]));
      holder.appendChild(pager(d.total, d.page, function (p) {
        state.accounts.page = p;
        load();
      }));
    }).catch(function (err) {
      clear(holder);
      holder.appendChild(el('div', { class: 'empty', text: '加载失败：' + err.message }));
    });
  }

  load();
}

/* ==========================================================================
   学生管理
   ========================================================================== */

function renderStudents(root) {
  var addBtn = el('button', {
    class: 'btn btn-primary', text: '新增学生', attrs: { type: 'button' },
    on: { click: function () { studentDialog(null); } }
  });
  root.appendChild(pageHead('学生管理', '按学号或姓名搜索，支持按班级筛选', [addBtn]));

  var search = inputEl('search', state.students.keyword, { placeholder: '搜索学号或姓名，回车确认' });
  var clearBtn = el('button', {
    class: 'btn btn-sm', text: '清空', attrs: { type: 'button' },
    on: { click: function () { search.value = ''; state.students.keyword = ''; state.students.page = 1; load(); } }
  });
  var classSel = selectEl([{ value: 0, text: '全部班级' }], state.students.classId, { style: 'width:160px' });

  fetchAll('/api/classes').then(function (d) {
    d.items.forEach(function (c) {
      var o = el('option', { text: c.name });
      o.value = String(c.id);
      classSel.appendChild(o);
    });
    classSel.value = String(state.students.classId);
  }).catch(function () { /* 下拉失败不阻塞列表 */ });

  search.addEventListener('keydown', function (e) {
    if (e.key === 'Enter') {
      e.preventDefault();
      state.students.keyword = search.value.trim();
      state.students.page = 1;
      load();
    }
  });
  classSel.addEventListener('change', function () {
    state.students.classId = parseInt(classSel.value, 10) || 0;
    state.students.page = 1;
    load();
  });

  root.appendChild(el('div', { class: 'toolbar' }, [search, clearBtn, classSel]));

  /* FR-28 批量操作：勾选后统一改班级或删除 */
  var selected = {};
  var selInfo = el('span', { class: 'muted', text: '未选中' });
  var batchClass = selectEl([{ value: 0, text: '目标班级' }], 0, { style: 'width:160px' });
  var moveBtn = el('button', {
    class: 'btn', text: '批量改班', attrs: { type: 'button' },
    on: {
      click: function () {
        var ids = Object.keys(selected).map(Number);
        var cid = parseInt(batchClass.value, 10) || 0;

        if (!ids.length) { toast('请先勾选学生', 'error'); return; }
        if (!cid) { toast('请选择目标班级', 'error'); return; }
        api('/api/students/batch-update', { method: 'POST', body: { ids: ids, class_id: cid } })
          .then(function (d) {
            toast('已把 ' + d.updated + ' 名学生转入新班级', 'ok');
            selected = {};
            load();
          })
          .catch(showError);
      }
    }
  });
  var delBtn = el('button', {
    class: 'btn btn-danger', text: '批量删除', attrs: { type: 'button' },
    on: {
      click: function () {
        var ids = Object.keys(selected).map(Number);

        if (!ids.length) { toast('请先勾选学生', 'error'); return; }
        openModal({
          title: '批量删除学生',
          body: el('p', {
            class: 'muted',
            text: '将删除 ' + ids.length + ' 名学生。已有成绩的学生会被跳过，并在结果里说明原因。'
          }),
          buttons: [
            { text: '取消', onClick: function (close) { close(); } },
            {
              text: '确认删除', class: 'btn-danger',
              onClick: function (close, btn) {
                btn.disabled = true;
                btn.textContent = '处理中…';
                api('/api/students/batch-delete', { method: 'POST', body: { ids: ids } })
                  .then(function (d) {
                    close();
                    var msg = '已删除 ' + d.deleted + ' 名';
                    if (d.skipped && d.skipped.length) {
                      msg += '，跳过 ' + d.skipped.length + ' 名：' + d.skipped[0].reason;
                    }
                    toast(msg, d.skipped && d.skipped.length ? 'error' : 'ok');
                    selected = {};
                    load();
                  })
                  .catch(function (err) {
                    btn.disabled = false;
                    btn.textContent = '确认删除';
                    showError(err);
                  });
              }
            }
          ]
        });
      }
    }
  });
  root.appendChild(el('div', { class: 'toolbar' }, [selInfo, batchClass, moveBtn, delBtn]));

  fetchAll('/api/classes').then(function (d) {
    clear(batchClass);
    batchClass.appendChild(el('option', { text: '目标班级', attrs: { value: '0' } }));
    d.items.forEach(function (c) {
      var o = el('option', { text: c.name });
      o.value = String(c.id);
      batchClass.appendChild(o);
    });
  }).catch(function () { /* 下拉失败不影响列表 */ });

  var holder = el('div');
  root.appendChild(holder);

  function load() {
    clear(holder);
    holder.appendChild(el('div', { class: 'table-wrap' }, [
      el('table', { class: 'data' }, [
        el('thead', {}, [el('tr', {}, [el('th', { text: '加载中…' })])])
      ])
    ]));

    var q = '/api/students?keyword=' + encodeURIComponent(state.students.keyword) +
      '&class_id=' + state.students.classId +
      '&sort=' + state.students.sort +
      '&page=' + state.students.page;

    api(q).then(function (d) {
      clear(holder);
      var cols = [
        {
          label: '选', render: function (r) {
            var box = el('input', { attrs: { type: 'checkbox' } });

            if (selected[r.id]) { box.checked = true; }
            box.addEventListener('change', function () {
              if (box.checked) { selected[r.id] = true; } else { delete selected[r.id]; }
              var n = Object.keys(selected).length;

              selInfo.textContent = n ? ('已选 ' + n + ' 人') : '未选中';
            });
            return box;
          }
        },
        { label: '学号', sortKey: 'no', cls: 'mono', render: function (r) { return r.student_no; } },
        { label: '姓名', sortKey: 'name', render: function (r) { return r.name; } },
        { label: '性别', render: function (r) { return r.gender; } },
        { label: '班级', sortKey: 'class', render: function (r) { return r.class_name || '—'; } },
        { label: '入学年份', cls: 'num', render: function (r) { return r.enroll_year; } },
        { label: '手机', cls: 'mono', render: function (r) { return r.phone || '—'; } },
        { label: '邮箱', render: function (r) { return r.email || '—'; } },
        {
          label: '状态', render: function (r) {
            return r.active === 1
              ? el('span', { class: 'tag tag-green', text: '在读' })
              : el('span', { class: 'tag tag-gray', text: '离校' });
          }
        },
        {
          label: '操作', cls: 'actions', render: function (r) {
            return el('span', {}, [
              el('button', {
                class: 'link-btn', text: '编辑', attrs: { type: 'button' },
                on: { click: function () { studentDialog(r); } }
              }),
              el('button', {
                class: 'link-btn danger', text: '删除', attrs: { type: 'button' },
                on: {
                  click: function () {
                    confirmDelete('删除学生', '删除后该学生的所有成绩记录也将无法查询，此操作不可撤销。确认删除 ' +
                      r.name + '（' + r.student_no + '）？', function () {
                      return api('/api/students/' + r.id, { method: 'DELETE' }).then(load);
                    });
                  }
                }
              })
            ]);
          }
        }
      ];
      holder.appendChild(el('div', { class: 'table-wrap' }, [
        buildTable(cols, d.items, {
          sortKey: state.students.sort,
          onSort: function (key) { state.students.sort = key; state.students.page = 1; load(); }
        })
      ]));
      holder.appendChild(pager(d.total, d.page, function (p) {
        state.students.page = p;
        load();
      }));
      setFieldError({ err: { textContent: '' }, input: search }, '');
    }).catch(function (err) {
      clear(holder);
      holder.appendChild(el('div', { class: 'empty', text: '加载失败：' + err.message }));
    });
  }

  load();
}

function studentDialog(row) {
  var isEdit = !!row;
  var noF, nameF, genderF, classF, yearF, phoneF, emailF, activeF;
  var classes = [];

  var form = el('form', { attrs: { novalidate: 'novalidate' } });
  var grid = el('div', { class: 'form-grid' });

  noF = fieldWrap('学号', inputEl('text', isEdit ? row.student_no : '', { maxlength: '19' }), true);
  nameF = fieldWrap('姓名', inputEl('text', isEdit ? row.name : '', { maxlength: '31' }), true);
  genderF = fieldWrap('性别', selectEl([{ value: '男', text: '男' }, { value: '女', text: '女' }],
    isEdit ? row.gender : '男'), true);
  classF = fieldWrap('班级', selectEl([{ value: 0, text: '请选择班级' }], isEdit ? row.class_id : 0), true);
  yearF = fieldWrap('入学年份', inputEl('number', isEdit ? row.enroll_year : 2026, { min: '2000', max: '2100' }), true);
  phoneF = fieldWrap('手机', inputEl('text', isEdit ? row.phone : '', { maxlength: '19' }));
  emailF = fieldWrap('邮箱', inputEl('text', isEdit ? row.email : '', { maxlength: '63' }));
  activeF = fieldWrap('状态', selectEl([{ value: 1, text: '在读' }, { value: 0, text: '离校' }],
    isEdit ? row.active : 1), true);

  grid.appendChild(noF.wrap);
  grid.appendChild(nameF.wrap);
  grid.appendChild(genderF.wrap);
  grid.appendChild(classF.wrap);
  grid.appendChild(yearF.wrap);
  grid.appendChild(activeF.wrap);
  grid.appendChild(phoneF.wrap);
  grid.appendChild(emailF.wrap);
  form.appendChild(grid);

  function validateNo(show) {
    var v = noF.input.value.trim();
    if (!v) { if (show) { setFieldError(noF, '学号不能为空'); } return false; }
    if (!/^[A-Za-z0-9_-]{1,19}$/.test(v)) {
      if (show) { setFieldError(noF, '只能包含字母、数字、- 和 _，长度 1–19'); }
      return false;
    }
    setFieldError(noF, '');
    return true;
  }

  function validateName(show) {
    var v = nameF.input.value.trim();
    if (!v) { if (show) { setFieldError(nameF, '姓名不能为空'); } return false; }
    if (v.length > 31 || v.indexOf('|') >= 0) {
      if (show) { setFieldError(nameF, '姓名不能包含竖线，长度不超过 31'); }
      return false;
    }
    setFieldError(nameF, '');
    return true;
  }

  function validateClass(show) {
    var v = parseInt(classF.input.value, 10);
    if (!v) { if (show) { setFieldError(classF, '请选择所属班级'); } return false; }
    setFieldError(classF, '');
    return true;
  }

  function validateYear(show) {
    var v = parseInt(yearF.input.value, 10);
    if (!v || v < 2000 || v > 2100) {
      if (show) { setFieldError(yearF, '入学年份需在 2000 到 2100 之间'); }
      return false;
    }
    setFieldError(yearF, '');
    return true;
  }

  noF.input.addEventListener('blur', function () { validateNo(true); });
  nameF.input.addEventListener('blur', function () { validateName(true); });
  classF.input.addEventListener('change', function () { validateClass(true); });
  yearF.input.addEventListener('blur', function () { validateYear(true); });

  form.addEventListener('submit', function (e) { e.preventDefault(); submit(); });

  var m = openModal({
    title: isEdit ? '编辑学生' : '新增学生',
    body: form,
    buttons: [
      { text: '取消', class: '', onClick: function (close) { close(); } },
      {
        text: isEdit ? '保存修改' : '新增学生', class: 'btn-primary',
        onClick: function (close, btn) { submit(close, btn); }
      }
    ]
  });

  fetchAll('/api/classes').then(function (d) {
    classes = d.items;
    clear(classF.input);
    classF.input.appendChild(el('option', { text: '请选择班级', attrs: { value: '0' } }));
    classes.forEach(function (c) {
      var o = el('option', { text: c.name });
      o.value = String(c.id);
      if (isEdit && c.id === row.class_id) { o.selected = true; }
      classF.input.appendChild(o);
    });
    if (isEdit) { classF.input.value = String(row.class_id); }
  }).catch(function () {
    setFieldError(classF, '班级列表加载失败，请刷新页面重试');
  });

  function submit(close, btn) {
    var ok = validateNo(true) && validateName(true) && validateClass(true) && validateYear(true);
    if (!ok) { return; }

    var payload = {
      student_no: noF.input.value.trim(),
      name: nameF.input.value.trim(),
      gender: genderF.input.value,
      class_id: parseInt(classF.input.value, 10),
      enroll_year: parseInt(yearF.input.value, 10),
      phone: phoneF.input.value.trim(),
      email: emailF.input.value.trim(),
      active: parseInt(activeF.input.value, 10)
    };

    if (btn) { btn.disabled = true; btn.textContent = '处理中…'; }
    var p = isEdit
      ? api('/api/students/' + row.id, { method: 'PUT', body: payload })
      : api('/api/students', { method: 'POST', body: payload });

    p.then(function () {
      if (close) { close(); }
      toast(isEdit ? '已保存修改' : '已新增学生', 'ok');
      if (state.view === 'students') { navigate('students'); }
    }).catch(function (err) {
      if (btn) { btn.disabled = false; btn.textContent = isEdit ? '保存修改' : '新增学生'; }
      showError(err);
    });
  }
}

/* ==========================================================================
   班级管理
   ========================================================================== */

function renderClasses(root) {
  var addBtn = el('button', {
    class: 'btn btn-primary', text: '新增班级', attrs: { type: 'button' },
    on: { click: function () { classDialog(null); } }
  });
  root.appendChild(pageHead('班级管理', '班内仍有学生时不能删除', [addBtn]));

  var search = inputEl('search', state.classes.keyword, { placeholder: '搜索班级名或专业，回车确认' });
  var clearBtn = el('button', {
    class: 'btn btn-sm', text: '清空', attrs: { type: 'button' },
    on: { click: function () { search.value = ''; state.classes.keyword = ''; state.classes.page = 1; load(); } }
  });
  search.addEventListener('keydown', function (e) {
    if (e.key === 'Enter') {
      e.preventDefault();
      state.classes.keyword = search.value.trim();
      state.classes.page = 1;
      load();
    }
  });
  root.appendChild(el('div', { class: 'toolbar' }, [search, clearBtn]));

  var holder = el('div');
  root.appendChild(holder);

  function load() {
    clear(holder);
    api('/api/classes?keyword=' + encodeURIComponent(state.classes.keyword) +
      '&page=' + state.classes.page).then(function (d) {
      var cols = [
        { label: '班级', render: function (r) { return r.name; } },
        { label: '专业', render: function (r) { return r.major || '—'; } },
        { label: '入学年份', cls: 'num', render: function (r) { return r.grade_year; } },
        { label: '班主任', render: function (r) { return r.advisor || '—'; } },
        { label: '在册学生', cls: 'num', render: function (r) { return r.student_count; } },
        {
          label: '操作', cls: 'actions', render: function (r) {
            return el('span', {}, [
              el('button', {
                class: 'link-btn', text: '编辑', attrs: { type: 'button' },
                on: { click: function () { classDialog(r); } }
              }),
              el('button', {
                class: 'link-btn danger', text: '删除', attrs: { type: 'button' },
                on: {
                  click: function () {
                    confirmDelete('删除班级',
                      '该班现有 ' + r.student_count + ' 名学生。班内有学生时无法删除，需先把学生转到其他班级。确认删除「' + r.name + '」？',
                      function () {
                        return api('/api/classes/' + r.id, { method: 'DELETE' }).then(load);
                      });
                  }
                }
              })
            ]);
          }
        }
      ];
      holder.appendChild(el('div', { class: 'table-wrap' }, [buildTable(cols, d.items)]));
      holder.appendChild(pager(d.total, d.page, function (p) {
        state.classes.page = p;
        load();
      }));
    }).catch(function (err) {
      clear(holder);
      holder.appendChild(el('div', { class: 'empty', text: '加载失败：' + err.message }));
    });
  }

  load();
}

function classDialog(row) {
  var isEdit = !!row;
  var form = el('form', { attrs: { novalidate: 'novalidate' } });
  var nameF = fieldWrap('班级名', inputEl('text', isEdit ? row.name : '', { maxlength: '31' }), true);
  var majorF = fieldWrap('专业', inputEl('text', isEdit ? row.major : '', { maxlength: '31' }));
  var yearF = fieldWrap('入学年份', inputEl('number', isEdit ? row.grade_year : 2026, { min: '2000', max: '2100' }), true);
  var advisorF = fieldWrap('班主任', inputEl('text', isEdit ? row.advisor : '', { maxlength: '31' }));

  [nameF, majorF, yearF, advisorF].forEach(function (f) { form.appendChild(f.wrap); });

  nameF.input.addEventListener('blur', function () {
    if (!nameF.input.value.trim()) { setFieldError(nameF, '班级名不能为空'); } else { setFieldError(nameF, ''); }
  });
  yearF.input.addEventListener('blur', function () {
    var v = parseInt(yearF.input.value, 10);
    setFieldError(yearF, (!v || v < 2000 || v > 2100) ? '入学年份需在 2000 到 2100 之间' : '');
  });

  form.addEventListener('submit', function (e) { e.preventDefault(); submit(); });

  openModal({
    title: isEdit ? '编辑班级' : '新增班级',
    body: form,
    buttons: [
      { text: '取消', class: '', onClick: function (close) { close(); } },
      { text: isEdit ? '保存修改' : '新增班级', class: 'btn-primary', onClick: function (close, btn) { submit(close, btn); } }
    ]
  });

  function submit(close, btn) {
    var name = nameF.input.value.trim();
    var year = parseInt(yearF.input.value, 10);
    if (!name) { setFieldError(nameF, '班级名不能为空'); return; }
    if (!year || year < 2000 || year > 2100) { setFieldError(yearF, '入学年份需在 2000 到 2100 之间'); return; }

    var payload = {
      name: name,
      major: majorF.input.value.trim(),
      grade_year: year,
      advisor: advisorF.input.value.trim()
    };
    if (btn) { btn.disabled = true; btn.textContent = '处理中…'; }
    var p = isEdit
      ? api('/api/classes/' + row.id, { method: 'PUT', body: payload })
      : api('/api/classes', { method: 'POST', body: payload });

    p.then(function () {
      if (close) { close(); }
      toast(isEdit ? '已保存修改' : '已新增班级', 'ok');
      if (state.view === 'classes') { navigate('classes'); }
    }).catch(function (err) {
      if (btn) { btn.disabled = false; btn.textContent = isEdit ? '保存修改' : '新增班级'; }
      showError(err);
    });
  }
}

/* ==========================================================================
   课程管理
   ========================================================================== */

function renderCourses(root) {
  var addBtn = el('button', {
    class: 'btn btn-primary', text: '新增课程', attrs: { type: 'button' },
    on: { click: function () { courseDialog(null); } }
  });
  root.appendChild(pageHead('课程管理', '可按学期筛选，学期格式为 YYYY-YYYY-N', [addBtn]));

  var search = inputEl('search', state.courses.keyword, { placeholder: '搜索课程号、课程名或教师' });
  var term = inputEl('text', state.courses.term, { placeholder: '学期，如 2026-2027-1', style: 'width:180px' });
  var queryBtn = el('button', {
    class: 'btn', text: '查询', attrs: { type: 'button' },
    on: { click: function () { doSearch(); } }
  });
  var clearBtn = el('button', {
    class: 'btn btn-sm', text: '清空', attrs: { type: 'button' },
    on: { click: function () { search.value = ''; term.value = ''; doSearch(); } }
  });

  function doSearch() {
    state.courses.keyword = search.value.trim();
    state.courses.term = term.value.trim();
    state.courses.page = 1;
    load();
  }

  search.addEventListener('keydown', function (e) { if (e.key === 'Enter') { e.preventDefault(); doSearch(); } });
  term.addEventListener('keydown', function (e) { if (e.key === 'Enter') { e.preventDefault(); doSearch(); } });

  root.appendChild(el('div', { class: 'toolbar' }, [search, term, queryBtn, clearBtn]));

  var holder = el('div');
  root.appendChild(holder);

  function load() {
    clear(holder);
    api('/api/courses?keyword=' + encodeURIComponent(state.courses.keyword) +
      '&term=' + encodeURIComponent(state.courses.term) +
      '&sort=' + state.courses.sort +
      '&page=' + state.courses.page).then(function (d) {
      var cols = [
        { label: '课程号', sortKey: 'no', cls: 'mono', render: function (r) { return r.course_no; } },
        { label: '课程名', sortKey: 'name', render: function (r) { return r.name; } },
        { label: '学分', sortKey: 'credit', cls: 'num', render: function (r) { return fmt1(r.credit); } },
        { label: '学时', cls: 'num', render: function (r) { return r.hours; } },
        { label: '学期', cls: 'mono', render: function (r) { return r.term; } },
        { label: '教师', render: function (r) { return r.teacher || '—'; } },
        { label: '类别', render: function (r) { return r.category_text; } },
        {
          label: '操作', cls: 'actions', render: function (r) {
            return el('span', {}, [
              el('button', {
                class: 'link-btn', text: '编辑', attrs: { type: 'button' },
                on: { click: function () { courseDialog(r); } }
              }),
              el('button', {
                class: 'link-btn danger', text: '删除', attrs: { type: 'button' },
                on: {
                  click: function () {
                    confirmDelete('删除课程',
                      '该课程已录入的成绩记录也会一并失效。有成绩时无法删除课程。确认删除「' + r.name + '」？',
                      function () {
                        return api('/api/courses/' + r.id, { method: 'DELETE' }).then(load);
                      });
                  }
                }
              })
            ]);
          }
        }
      ];
      holder.appendChild(el('div', { class: 'table-wrap' }, [
        buildTable(cols, d.items, {
          sortKey: state.courses.sort,
          onSort: function (key) { state.courses.sort = key; state.courses.page = 1; load(); }
        })
      ]));
      holder.appendChild(pager(d.total, d.page, function (p) { state.courses.page = p; load(); }));
    }).catch(function (err) {
      clear(holder);
      holder.appendChild(el('div', { class: 'empty', text: '加载失败：' + err.message }));
    });
  }

  load();
}

function courseDialog(row) {
  var isEdit = !!row;
  var form = el('form', { attrs: { novalidate: 'novalidate' } });
  var grid = el('div', { class: 'form-grid' });

  var noF = fieldWrap('课程号', inputEl('text', isEdit ? row.course_no : '', { maxlength: '19' }), true);
  var nameF = fieldWrap('课程名', inputEl('text', isEdit ? row.name : '', { maxlength: '31' }), true);
  var creditF = fieldWrap('学分', inputEl('number', isEdit ? row.credit : 2, { step: '0.5', min: '0.5', max: '20' }), true);
  var hoursF = fieldWrap('学时', inputEl('number', isEdit ? row.hours : 32, { min: '0', max: '300' }), true);
  var termF = fieldWrap('学期', inputEl('text', isEdit ? row.term : '2026-2027-1', { maxlength: '15', placeholder: 'YYYY-YYYY-N' }), true);
  var teacherF = fieldWrap('任课教师', inputEl('text', isEdit ? row.teacher : '', { maxlength: '31' }));
  var catF = fieldWrap('类别', selectEl([{ value: 1, text: '必修' }, { value: 2, text: '选修' }],
    isEdit ? row.category : 1), true);

  [noF, nameF, creditF, hoursF, termF, teacherF, catF].forEach(function (f) { grid.appendChild(f.wrap); });
  form.appendChild(grid);

  noF.input.addEventListener('blur', function () {
    var v = noF.input.value.trim();
    if (!v) { setFieldError(noF, '课程号不能为空'); }
    else if (!/^[A-Za-z0-9_-]{1,19}$/.test(v)) { setFieldError(noF, '只能包含字母、数字、- 和 _，长度 1–19'); }
    else { setFieldError(noF, ''); }
  });
  termF.input.addEventListener('blur', function () {
    setFieldError(termF, /^\d{4}-\d{4}-[1-3]$/.test(termF.input.value.trim()) ? '' : '格式应为 YYYY-YYYY-N，例如 2026-2027-1');
  });
  creditF.input.addEventListener('blur', function () {
    var v = parseFloat(creditF.input.value);
    setFieldError(creditF, (isNaN(v) || v < 0.5 || v > 20) ? '学分需在 0.5 到 20 之间' : '');
  });

  form.addEventListener('submit', function (e) { e.preventDefault(); submit(); });

  openModal({
    title: isEdit ? '编辑课程' : '新增课程',
    body: form,
    buttons: [
      { text: '取消', class: '', onClick: function (close) { close(); } },
      { text: isEdit ? '保存修改' : '新增课程', class: 'btn-primary', onClick: function (close, btn) { submit(close, btn); } }
    ]
  });

  function submit(close, btn) {
    var no = noF.input.value.trim();
    var name = nameF.input.value.trim();
    var credit = parseFloat(creditF.input.value);
    var hours = parseInt(hoursF.input.value, 10);
    var termVal = termF.input.value.trim();

    if (!no || !/^[A-Za-z0-9_-]{1,19}$/.test(no)) { setFieldError(noF, '课程号不合法'); return; }
    if (!name) { setFieldError(nameF, '课程名不能为空'); return; }
    if (isNaN(credit) || credit < 0.5 || credit > 20) { setFieldError(creditF, '学分需在 0.5 到 20 之间'); return; }
    if (isNaN(hours) || hours < 0 || hours > 300) { setFieldError(hoursF, '学时需在 0 到 300 之间'); return; }
    if (!/^\d{4}-\d{4}-[1-3]$/.test(termVal)) { setFieldError(termF, '格式应为 YYYY-YYYY-N，例如 2026-2027-1'); return; }

    var payload = {
      course_no: no,
      name: name,
      credit: credit,
      hours: hours,
      term: termVal,
      teacher: teacherF.input.value.trim(),
      category: parseInt(catF.input.value, 10)
    };
    if (btn) { btn.disabled = true; btn.textContent = '处理中…'; }
    var p = isEdit
      ? api('/api/courses/' + row.id, { method: 'PUT', body: payload })
      : api('/api/courses', { method: 'POST', body: payload });

    p.then(function () {
      if (close) { close(); }
      toast(isEdit ? '已保存修改' : '已新增课程', 'ok');
      if (state.view === 'courses') { navigate('courses'); }
    }).catch(function (err) {
      if (btn) { btn.disabled = false; btn.textContent = isEdit ? '保存修改' : '新增课程'; }
      showError(err);
    });
  }
}

/* ==========================================================================
   成绩管理
   ========================================================================== */

function renderScores(root) {
  if (isTeacher() && state.scores.mode === 'student') { state.scores.mode = 'course'; }
  var actions = el('button', {
    class: 'btn btn-primary', text: '录入成绩', attrs: { type: 'button' },
    on: { click: function () { scoreDialog(); } }
  });
  root.appendChild(pageHead('成绩管理', isTeacher()
    ? '仅显示和管理本人任教课程的成绩，录入后总评由服务端计算'
    : '按学生或按课程查看，录入后总评由服务端计算', isTeacher() ? [] : [actions]));

  var tabs = el('div', { class: 'toolbar' });
  var byStudent = el('button', {
    class: 'btn ' + (state.scores.mode === 'student' ? 'btn-primary' : ''), text: '按学生查看',
    attrs: { type: 'button' },
    on: { click: function () { state.scores.mode = 'student'; navigate('scores'); } }
  });
  var byCourse = el('button', {
    class: 'btn ' + (state.scores.mode === 'course' ? 'btn-primary' : ''), text: '按课程查看',
    attrs: { type: 'button' },
    on: { click: function () { state.scores.mode = 'course'; navigate('scores'); } }
  });
  var bySheet = el('button', {
    class: 'btn ' + (state.scores.mode === 'sheet' ? 'btn-primary' : ''), text: '表格式录入',
    attrs: { type: 'button' },
    on: { click: function () { state.scores.mode = 'sheet'; navigate('scores'); } }
  });
  if (!isTeacher()) { tabs.appendChild(byStudent); }
  tabs.appendChild(byCourse);
  tabs.appendChild(bySheet);
  root.appendChild(tabs);

  /* FR-22：表格式录入是独立一屏，整班一次提交 */
  if (state.scores.mode === 'sheet') {
    renderScoreSheet(root);
    return;
  }

  var picker = el('div', { class: 'toolbar' });
  root.appendChild(picker);
  var holder = el('div');
  root.appendChild(holder);

  var sel = selectEl([{ value: 0, text: '加载中…' }], 0, { style: 'width:280px' });
  picker.appendChild(sel);

  if (state.scores.mode === 'student') {
    fetchAll('/api/students').then(function (d) {
      clear(sel);
      sel.appendChild(el('option', { text: '请选择学生', attrs: { value: '0' } }));
      d.items.forEach(function (s) {
        var o = el('option', { text: s.student_no + ' ' + s.name });
        o.value = String(s.id);
        sel.appendChild(o);
      });
      if (state.scores.studentId) { sel.value = String(state.scores.studentId); }
      if (state.scores.studentId) { load(); } else { showHint('请先选择一名学生'); }
    }).catch(function (err) { showHint('学生列表加载失败：' + err.message); });

    sel.addEventListener('change', function () {
      state.scores.studentId = parseInt(sel.value, 10) || 0;
      load();
    });

    function load() {
      clear(holder);
      api('/api/scores?student_id=' + state.scores.studentId).then(function (d) {
        var cols = [
          { label: '课程号', cls: 'mono', render: function (r) { return r.course_no; } },
          { label: '课程名', render: function (r) { return r.course_name; } },
          { label: '学分', cls: 'num', render: function (r) { return fmt1(r.credit); } },
          { label: '平时', cls: 'num', render: function (r) { return fmt1(r.usual); } },
          { label: '期末', cls: 'num', render: function (r) { return fmt1(r.exam); } },
          { label: '总评', cls: 'num', render: function (r) { return scoreTotalText(r); } },
          { label: '等级', render: function (r) { return tagFor(r.grade); } },
      !isTeacher() ? {
        label: '操作', cls: 'actions', render: function (r) {
          return el('button', {
            class: 'link-btn', text: '历史', attrs: { type: 'button' },
            on: { click: function () { historyDialog(r); } }
          });
        }
      } : null,
          {
            label: '操作', cls: 'actions', render: function (r) {
              return el('button', {
                class: 'link-btn', text: '历史', attrs: { type: 'button' },
                on: { click: function () { historyDialog(r); } }
              });
            }
          },
          { label: '更新时间', cls: 'mono', render: function (r) { return r.updated_at; } },
          {
            label: '操作', cls: 'actions', render: function (r) {
              return el('span', {}, [
                el('button', {
                  class: 'link-btn', text: '修改', attrs: { type: 'button' },
                  on: {
                    click: function () {
                      scoreDialog({ studentId: r.student_id, courseId: r.course_id, usual: r.usual, exam: r.exam });
                    }
                  }
                }),
                el('button', {
                  class: 'link-btn danger', text: '删除', attrs: { type: 'button' },
                  on: {
                    click: function () {
                      confirmDelete('删除成绩', '将删除 ' + r.student_name + ' 的「' + r.course_name +
                        '」成绩记录（总评 ' + fmt1(r.final_score) + '），删除后无法恢复。',
                        function () {
                          return api('/api/scores?student_id=' + r.student_id + '&course_id=' + r.course_id,
                            { method: 'DELETE' }).then(load);
                        });
                    }
                  }
                })
              ]);
            }
          }
        ];
        holder.appendChild(el('div', { class: 'table-wrap' }, [buildTable(cols, d.items)]));
      }).catch(function (err) {
        clear(holder);
        holder.appendChild(el('div', { class: 'empty', text: '加载失败：' + err.message }));
      });
    }
  } else {
    fetchAll('/api/courses').then(function (d) {
      clear(sel);
      sel.appendChild(el('option', { text: '请选择课程', attrs: { value: '0' } }));
      d.items.forEach(function (c) {
        var o = el('option', { text: c.course_no + ' ' + c.name });
        o.value = String(c.id);
        sel.appendChild(o);
      });
      if (state.scores.courseId) { sel.value = String(state.scores.courseId); }
      if (state.scores.courseId) { load(); } else { showHint('请先选择一门课程'); }
    }).catch(function (err) { showHint('课程列表加载失败：' + err.message); });

    sel.addEventListener('change', function () {
      state.scores.courseId = parseInt(sel.value, 10) || 0;
      load();
    });

    function load() {
      clear(holder);
      api('/api/scores?course_id=' + state.scores.courseId).then(function (d) {
        var cols = [
          { label: '学号', cls: 'mono', render: function (r) { return r.student_no; } },
          { label: '姓名', render: function (r) { return r.student_name; } },
          { label: '平时', cls: 'num', render: function (r) { return fmt1(r.usual); } },
          { label: '期末', cls: 'num', render: function (r) { return fmt1(r.exam); } },
          { label: '总评', cls: 'num', render: function (r) { return scoreTotalText(r); } },
          { label: '等级', render: function (r) { return tagFor(r.grade); } },
      !isTeacher() ? {
        label: '操作', cls: 'actions', render: function (r) {
          return el('button', {
            class: 'link-btn', text: '历史', attrs: { type: 'button' },
            on: { click: function () { historyDialog(r); } }
          });
        }
      } : null,
          !isTeacher() ? {
            label: '操作', cls: 'actions', render: function (r) {
              return el('button', {
                class: 'link-btn', text: '历史', attrs: { type: 'button' },
                on: { click: function () { historyDialog(r); } }
              });
            }
          } : null,
          { label: '更新时间', cls: 'mono', render: function (r) { return r.updated_at; } },
          {
            label: '操作', cls: 'actions', render: function (r) {
              return el('button', {
                class: 'link-btn danger', text: '删除', attrs: { type: 'button' },
                on: {
                  click: function () {
                    confirmDelete('删除成绩', '将删除 ' + r.student_name + ' 的「' + r.course_name + '」成绩记录。',
                      function () {
                        return api('/api/scores?student_id=' + r.student_id + '&course_id=' + r.course_id,
                          { method: 'DELETE' }).then(load);
                      });
                  }
                }
              });
            }
          }
        ];
        cols = cols.filter(Boolean);
        holder.appendChild(el('div', { class: 'table-wrap' }, [buildTable(cols, d.items)]));
      }).catch(function (err) {
        clear(holder);
        holder.appendChild(el('div', { class: 'empty', text: '加载失败：' + err.message }));
      });
    }
  }

  function showHint(text) {
    clear(holder);
    holder.appendChild(el('div', { class: 'empty', text: text }));
  }
}

/* ==========================================================================
   表格式录入（FR-22）：一次给整班录分，整批提交、整批生效
   ========================================================================== */

function renderScoreSheet(root) {
  var coSel = selectEl([{ value: 0, text: '加载中…' }], state.scores.sheetCourseId,
    { style: 'width:340px' });
  var saveBtn = el('button', {
    class: 'btn btn-primary', text: '提交整批', attrs: { type: 'button', disabled: 'disabled' },
    on: { click: function () { submit(); } }
  });
  var hint = el('span', { class: 'page-desc', text: (isTeacher() ? '仅可管理本人任教课程。' : '') +
    '只提交填过的行；整批校验通过才会写入，任一行不合法则一条都不写' });

  root.appendChild(el('div', { class: 'toolbar' }, [coSel, saveBtn, hint]));

  var holder = el('div');
  root.appendChild(holder);

  var rows = [];

  fetchAll('/api/courses').then(function (d) {
    clear(coSel);
    coSel.appendChild(el('option', { text: '请选择课程', attrs: { value: '0' } }));
    d.items.forEach(function (c) {
      var o = el('option', { text: c.course_no + ' ' + c.name + '（' + c.term + '）' });
      o.value = String(c.id);
      coSel.appendChild(o);
    });
    coSel.value = String(state.scores.sheetCourseId || 0);
    coSel.addEventListener('change', function () {
      state.scores.sheetCourseId = parseInt(coSel.value, 10) || 0;
      load();
    });
    load();
  }).catch(function (err) {
    holder.appendChild(el('div', { class: 'empty', text: '课程列表加载失败：' + err.message }));
  });

  function load() {
    clear(holder);
    rows = [];
    saveBtn.disabled = true;

    if (!state.scores.sheetCourseId) {
      holder.appendChild(el('div', { class: 'empty', text: '请先选择一门课程' }));
      return;
    }
    holder.appendChild(el('div', { class: 'table-wrap' }, [
      el('table', { class: 'data' }, [
        el('thead', {}, [el('tr', {}, [el('th', { text: '加载中…' })])])
      ])
    ]));

    api('/api/scores/sheet?course_id=' + state.scores.sheetCourseId).then(function (d) {
      clear(holder);
      var table = el('table', { class: 'data' });
      table.appendChild(el('thead', {}, [el('tr', {}, [
        el('th', { text: '学号' }), el('th', { text: '姓名' }), el('th', { text: '班级' }),
        el('th', { text: '平时' }), el('th', { text: '期末' }), el('th', { text: '状态' }),
        el('th', { text: '总评' })
      ])]));

      var tbody = el('tbody');
      d.items.forEach(function (it, idx) {
        var normal = (it.status || 0) === 0;
        var uIn = inputEl('number', (it.recorded && normal) ? fmt1(it.usual) : '',
          { step: '0.1', min: '0', max: '100', style: 'width:88px' });
        var eIn = inputEl('number', (it.recorded && normal) ? fmt1(it.exam) : '',
          { step: '0.1', min: '0', max: '100', style: 'width:88px' });
        var stSel = selectEl(SCORE_STATUS_OPTIONS, it.status || 0, { style: 'width:96px' });
        var totalCell = el('td', { class: 'num' });
        var tr = el('tr');

        function paintTotal() {
          var st = parseInt(stSel.value, 10) || 0;
          if (st !== 0) {
            totalCell.textContent = SCORE_STATUS_OPTIONS[st].text;
            return;
          }
          var u = parseFloat(uIn.value);
          var e = parseFloat(eIn.value);
          if (isNaN(u) || isNaN(e)) { totalCell.textContent = '—'; return; }
          /* 前端只做预览，最终值以服务端回填为准 */
          totalCell.textContent = fmt1(Math.round((u * 0.3 + e * 0.7) * 10) / 10);
        }

        stSel.addEventListener('change', function () {
          var st = parseInt(stSel.value, 10) || 0;
          uIn.disabled = (st !== 0);
          eIn.disabled = (st !== 0);
          if (st !== 0) { uIn.value = ''; eIn.value = ''; }
          paintTotal();
        });
        uIn.addEventListener('input', paintTotal);
        eIn.addEventListener('input', paintTotal);

        /* Enter 下移一行、同列继续录，比用鼠标点快 */
        function downOnEnter(input, nextIdx) {
          input.addEventListener('keydown', function (ev) {
            if (ev.key !== 'Enter') { return; }
            ev.preventDefault();
            var next = rows[nextIdx];
            if (next) { (input === next.uIn ? next.uIn : next.eIn).focus(); }
          });
        }

        uIn.disabled = !normal;
        eIn.disabled = !normal;

        tr.appendChild(el('td', { class: 'mono', text: it.student_no }));
        tr.appendChild(el('td', { text: it.name }));
        tr.appendChild(el('td', { text: it.class_name || '—' }));
        tr.appendChild(el('td', {}, [uIn]));
        tr.appendChild(el('td', {}, [eIn]));
        tr.appendChild(el('td', {}, [stSel]));
        tr.appendChild(totalCell);
        tbody.appendChild(tr);

        rows.push({ id: it.student_id, uIn: uIn, eIn: eIn, stSel: stSel, tr: tr });
        paintTotal();
        downOnEnter(uIn, idx + 1);
        downOnEnter(eIn, idx + 1);
      });

      table.appendChild(tbody);
      holder.appendChild(el('div', { class: 'table-wrap' }, [table]));
      holder.appendChild(el('p', {
        class: 'page-desc',
        text: '共 ' + d.items.length + ' 名学生；已录分数的会带出原值，改完整批提交即覆盖。'
      }));
      saveBtn.disabled = false;
    }).catch(function (err) {
      clear(holder);
      holder.appendChild(el('div', { class: 'empty', text: '名单加载失败：' + err.message }));
    });
  }

  function submit() {
    var payload = [];
    var map = [];
    var i;
    var badAt = 0;

    for (i = 0; i < rows.length; i++) {
      var r = rows[i];
      var st = parseInt(r.stSel.value, 10) || 0;
      var u = r.uIn.value.trim();
      var e = r.eIn.value.trim();

      r.tr.style.background = '';
      if (st === 0 && u === '' && e === '') { continue; }   /* 没填就跳过，不算错误 */

      if (st === 0) {
        var uv = parseFloat(u);
        var ev = parseFloat(e);
        if (isNaN(uv) || uv < 0 || uv > 100 || isNaN(ev) || ev < 0 || ev > 100) {
          r.tr.style.background = '#fee2e2';
          badAt = i + 1;
          continue;
        }
        payload.push({ student_id: r.id, usual: uv, exam: ev, status: 0 });
      } else {
        payload.push({ student_id: r.id, status: st });
      }
      map.push({ el: r });
    }

    if (badAt) {
      toast('第 ' + badAt + ' 行的分数不合法：需在 0 到 100 之间', 'error');
      return;
    }
    if (payload.length === 0) {
      toast('没有需要提交的行：请至少填写一名学生的分数或状态', 'error');
      return;
    }

    saveBtn.disabled = true;
    saveBtn.textContent = '提交中…';
    api('/api/scores/batch', {
      method: 'POST',
      body: { course_id: state.scores.sheetCourseId, rows: payload }
    }).then(function (d) {
      saveBtn.disabled = false;
      saveBtn.textContent = '提交整批';
      toast('已保存：新增 ' + d.inserted + ' 条，覆盖 ' + d.updated + ' 条', 'ok');
      load();
    }).catch(function (err) {
      saveBtn.disabled = false;
      saveBtn.textContent = '提交整批';
      /* 服务端会报「第 N 行」，N 对应本次提交的顺序，据此标红那一行 */
      var m = /第 (\d+) 行/.exec(err.message || '');
      if (m) {
        var k = parseInt(m[1], 10) - 1;
        if (map[k]) { map[k].el.tr.style.background = '#fee2e2'; }
      }
      showError(err);
    });
  }
}

function scoreDialog(preset) {
  var p = preset || {};
  var form = el('form', { attrs: { novalidate: 'novalidate' } });
  var stuSel = selectEl([{ value: 0, text: '加载中…' }], p.studentId || 0);
  var coSel = selectEl([{ value: 0, text: '加载中…' }], p.courseId || 0);
  var stuF = fieldWrap('学生', stuSel, true);
  var coF = fieldWrap('课程', coSel, true);
  var stSel = selectEl(SCORE_STATUS_OPTIONS, p.status || 0);
  var stF = fieldWrap('状态', stSel, true);
  var usualF = fieldWrap('平时分', inputEl('number', p.usual !== undefined ? p.usual : '', { step: '0.1', min: '0', max: '100' }), true);
  var examF = fieldWrap('期末分', inputEl('number', p.exam !== undefined ? p.exam : '', { step: '0.1', min: '0', max: '100' }), true);

  var result = el('div', { class: 'notice', attrs: { style: 'display:none' } });
  var formula = el('p', { class: 'page-desc', text: '总评 = 平时分 × 30% + 期末分 × 70%，由服务端计算并保留一位小数；这里不能直接填总评。选缺考／缓考／免修／违纪时不用填分数。' });

  [stuF, coF, stF, usualF, examF].forEach(function (f) { form.appendChild(f.wrap); });
  form.appendChild(formula);
  form.appendChild(result);

  stSel.addEventListener('change', function () {
    var normal = parseInt(stSel.value, 10) === 0;

    usualF.input.disabled = !normal;
    examF.input.disabled = !normal;
    if (!normal) {
      usualF.input.value = '';
      examF.input.value = '';
      setFieldError(usualF, '');
      setFieldError(examF, '');
    }
  });

  /* 打开「修改成绩」时按已有状态决定分数框是否可编辑 */
  if ((parseInt(stSel.value, 10) || 0) !== 0) {
    usualF.input.disabled = true;
    examF.input.disabled = true;
  }

  [stuF.input, coF.input, usualF.input, examF.input].forEach(function (n) {
    n.addEventListener('keydown', function (e) {
      if (e.key === 'Enter') { e.preventDefault(); submit(null, null); }
    });
  });

  openModal({
    title: p.studentId ? '修改成绩' : '录入成绩',
    body: form,
    wide: true,
    buttons: [
      { text: '关闭', class: '', onClick: function (close) { close(); } },
      { text: '保存成绩', class: 'btn-primary', onClick: function (close, btn) { submit(close, btn); } }
    ]
  });

  Promise.all([fetchAll('/api/students'), fetchAll('/api/courses')]).then(function (res) {
    clear(stuSel);
    stuSel.appendChild(el('option', { text: '请选择学生', attrs: { value: '0' } }));
    res[0].items.forEach(function (s) {
      var o = el('option', { text: s.student_no + ' ' + s.name });
      o.value = String(s.id);
      stuSel.appendChild(o);
    });
    clear(coSel);
    coSel.appendChild(el('option', { text: '请选择课程', attrs: { value: '0' } }));
    res[1].items.forEach(function (c) {
      var o = el('option', { text: c.course_no + ' ' + c.name });
      o.value = String(c.id);
      coSel.appendChild(o);
    });
    if (p.studentId) { stuSel.value = String(p.studentId); }
    if (p.courseId) { coSel.value = String(p.courseId); }
  }).catch(function (err) {
    showError(err);
  });

  function submit(close, btn) {
    var sid = parseInt(stuSel.value, 10) || 0;
    var cid = parseInt(coSel.value, 10) || 0;
    var status = parseInt(stSel.value, 10) || 0;
    var normal = status === 0;
    var usual = parseFloat(usualF.input.value);
    var exam = parseFloat(examF.input.value);
    var ok = true;

    if (!sid) { setFieldError(stuF, '请选择学生'); ok = false; } else { setFieldError(stuF, ''); }
    if (!cid) { setFieldError(coF, '请选择课程'); ok = false; } else { setFieldError(coF, ''); }
    /* 非正常状态不填分数，也就不校验分数 */
    if (normal) {
      if (isNaN(usual) || usual < 0 || usual > 100) { setFieldError(usualF, '平时分需在 0 到 100 之间'); ok = false; }
      else { setFieldError(usualF, ''); }
      if (isNaN(exam) || exam < 0 || exam > 100) { setFieldError(examF, '期末分需在 0 到 100 之间'); ok = false; }
      else { setFieldError(examF, ''); }
    } else {
      usual = 0;
      exam = 0;
    }
    if (!ok) { return; }

    if (btn) { btn.disabled = true; btn.textContent = '处理中…'; }
    api('/api/scores', { method: 'POST', body: { student_id: sid, course_id: cid, usual: usual, exam: exam, status: status } })
      .then(function (d) {
        if (btn) { btn.disabled = false; btn.textContent = '保存成绩'; }
        /* 总评由服务端算出，这里只做回显，不在前端参与计算 */
        var shown = (d.status && d.status !== 0) ? d.status_text : ('总评 ' + fmt1(d.final_score) + '（' + d.grade + '）');
        result.style.display = 'block';
        result.textContent = '已保存：' + shown + '，更新时间 ' + (d.updated_at || '');
        toast('成绩已保存：' + shown, 'ok');
        if (state.view === 'scores') { navigate('scores'); }
      })
      .catch(function (err) {
        if (btn) { btn.disabled = false; btn.textContent = '保存成绩'; }
        showError(err);
      });
  }
}

/* ==========================================================================
   统计报表
   ========================================================================== */

function renderStats(root) {
  root.appendChild(pageHead('统计报表', '全部数值由服务端按 BR-01 与 BR-10 计算，前端不参与运算'));

  var tabs = el('div', { class: 'toolbar' });
  var defs = [
    { key: 'course', text: '课程统计' },
    { key: 'class', text: '班级统计' },
    { key: 'rank', text: '班级排名' },
    { key: 'gpa', text: '学生 GPA' }
  ];
  defs.forEach(function (d) {
    tabs.appendChild(el('button', {
      class: 'btn ' + (state.stats.tab === d.key ? 'btn-primary' : ''),
      text: d.text, attrs: { type: 'button' },
      on: { click: function () { state.stats.tab = d.key; navigate('stats'); } }
    }));
  });
  root.appendChild(tabs);

  var picker = el('div', { class: 'toolbar' });
  var holder = el('div');
  root.appendChild(picker);
  root.appendChild(holder);

  var sel = selectEl([{ value: 0, text: '加载中…' }], 0, { style: 'width:280px' });
  picker.appendChild(sel);

  /* FR-23：学期下拉。选项从课程表去重得到，空值表示"全部学期"（与不加学期时一致） */
  var termSel = selectEl([{ value: '', text: '全部学期' }], state.stats.term || '',
    { style: 'width:180px' });
  picker.appendChild(termSel);
  fetchAll('/api/courses').then(function (d) {
    var seen = {};
    clear(termSel);
    termSel.appendChild(el('option', { text: '全部学期', attrs: { value: '' } }));
    d.items.forEach(function (c) {
      if (!c.term || seen[c.term]) { return; }
      seen[c.term] = 1;
      var o = el('option', { text: c.term });
      o.value = c.term;
      termSel.appendChild(o);
    });
    termSel.value = state.stats.term || '';
  }).catch(function () { /* 学期选项加载失败不阻塞统计 */ });
  termSel.addEventListener('change', function () {
    state.stats.term = termSel.value;
    run();
  });

  function withTerm(path) {
    if (!state.stats.term) { return path; }
    return path + (path.indexOf('?') >= 0 ? '&' : '?') + 'term=' + encodeURIComponent(state.stats.term);
  }

  var tab = state.stats.tab;

  if (tab === 'course') {
    fetchAll('/api/courses').then(function (d) {
      fillSelect(d.items, 'course_no', 'name', '请选择课程', 'courseId', 'id');
      run();   /* 没选课也要渲染一次，否则整页看起来是空白 */
    });
    sel.addEventListener('change', function () {
      state.stats.courseId = parseInt(sel.value, 10) || 0;
      run();
    });
  } else if (tab === 'class') {
    fetchAll('/api/classes').then(function (d) {
      clear(sel);
      var optAll = el('option', { text: '全部班级' });
      optAll.value = '0';
      sel.appendChild(optAll);
      d.items.forEach(function (c) {
        var o = el('option', { text: c.name });
        o.value = String(c.id);
        sel.appendChild(o);
      });
      if (state.stats.classId) { sel.value = String(state.stats.classId); }
      run();
    });
    sel.addEventListener('change', function () {
      state.stats.classId = parseInt(sel.value, 10) || 0;
      run();
    });
  } else if (tab === 'rank') {
    fetchAll('/api/classes').then(function (d) {
      clear(sel);
      sel.appendChild(el('option', { text: '请选择班级', attrs: { value: '0' } }));
      d.items.forEach(function (c) {
        var o = el('option', { text: c.name });
        o.value = String(c.id);
        sel.appendChild(o);
      });
      if (state.stats.classId) { sel.value = String(state.stats.classId); }
      run();
    });
    sel.addEventListener('change', function () {
      state.stats.classId = parseInt(sel.value, 10) || 0;
      run();
    });
  } else {
    fetchAll('/api/students').then(function (d) {
      fillSelect(d.items, 'student_no', 'name', '请选择学生', 'studentId', 'id');
      run();
    });
    sel.addEventListener('change', function () {
      state.stats.studentId = parseInt(sel.value, 10) || 0;
      run();
    });
  }

  function fillSelect(items, codeKey, nameKey, placeholder, stateKey, idKey) {
    clear(sel);
    sel.appendChild(el('option', { text: placeholder, attrs: { value: '0' } }));
    items.forEach(function (it) {
      var o = el('option', { text: it[codeKey] + ' ' + it[nameKey] });
      o.value = String(it[idKey]);
      sel.appendChild(o);
    });
    if (state.stats[stateKey]) { sel.value = String(state.stats[stateKey]); }
  }

  function run() {
    clear(holder);
    if (tab === 'course') { runCourse(); }
    else if (tab === 'class') { runClass(); }
    else if (tab === 'rank') { runRank(); }
    else { runGpa(); }
  }

  function statCards(cards) {
    var grid = el('div', { class: 'stat-grid' });
    cards.forEach(function (c) {
      grid.appendChild(el('div', { class: 'stat-card' }, [
        el('div', { class: 'stat-label', text: c.label }),
        el('div', { class: 'stat-value' }, c.unit
          ? [document.createTextNode(c.value), el('small', { text: ' ' + c.unit })]
          : [document.createTextNode(c.value)])
      ]));
    });
    return grid;
  }

  function bars(dist, labels) {
    if (window.ZHCharts) { return window.ZHCharts.bar(dist, labels); }
    if (!Array.isArray(dist) || !Array.isArray(labels) || !dist.length) {
      return el('p', { class: 'muted', text: '暂无分布数据' });
    }
    var max = 1;
    dist.forEach(function (n) { if (n > max) { max = n; } });
    var box = el('div', { class: 'bars' });
    dist.forEach(function (n, i) {
      var track = el('div', { class: 'bar-track' }, [
        el('div', { class: 'bar-fill', attrs: { style: 'width:' + Math.round(n / max * 100) + '%' } })
      ]);
      box.appendChild(el('div', { class: 'bar-row' }, [
        el('span', { class: 'bar-label', text: labels[i] }),
        track,
        el('span', { class: 'bar-count', text: String(n) })
      ]));
    });
    return box;
  }

  function runCourse() {
    if (!state.stats.courseId) {
      holder.appendChild(el('div', { class: 'empty', text: '请选择一门课程查看统计' }));
      return;
    }
    api(withTerm('/api/stats/course/' + state.stats.courseId)).then(function (d) {
      holder.appendChild(statCards([
        { label: '有效成绩', value: d.count, unit: '人' },
        { label: '平均分', value: fmt2(d.average) },
        { label: '最高分', value: fmt1(d.highest) },
        { label: '最低分', value: fmt1(d.lowest) },
        { label: '及格率', value: d.pass_rate_text }
      ]));
      holder.appendChild(el('div', { class: 'card' }, [
        el('h3', { class: 'card-title', text: d.course_name + ' · 分数段分布' }),
        bars(d.distribution, d.distribution_labels)
      ]));
    }).catch(function (err) {
      holder.appendChild(el('div', { class: 'empty', text: err.message }));
    });
  }

  function runClass() {
    api(withTerm('/api/stats/class/' + state.stats.classId)).then(function (d) {
      holder.appendChild(statCards([
        { label: '有成绩学生', value: d.count, unit: '人' },
        { label: '平均分', value: fmt2(d.average) },
        { label: '最高分', value: fmt1(d.highest) },
        { label: '最低分', value: fmt1(d.lowest) },
        { label: '及格率', value: d.pass_rate_text }
      ]));
      holder.appendChild(el('div', { class: 'card' }, [
        el('h3', { class: 'card-title', text: d.class_name + ' · 加权平均分分布' }),
        bars(d.distribution, d.distribution_labels)
      ]));
    }).catch(function (err) {
      holder.appendChild(el('div', { class: 'empty', text: err.message }));
    });
  }

  function runRank() {
    if (!state.stats.classId) {
      holder.appendChild(el('div', { class: 'empty', text: '请选择班级查看排名' }));
      return;
    }
    api(withTerm('/api/stats/rank/' + state.stats.classId)).then(function (d) {
      var cols = [
        { label: '名次', cls: 'num', render: function (r) { return r.rank; } },
        { label: '学号', cls: 'mono', render: function (r) { return r.student_no; } },
        { label: '姓名', render: function (r) { return r.name; } },
        { label: '加权平均分', cls: 'num', render: function (r) { return fmt2(r.weighted_average); } },
        { label: 'GPA', cls: 'num', render: function (r) { return fmt2(r.gpa); } }
      ];
      var rows = Array.isArray(d.items) ? d.items : [];
      var table = el('div', { class: 'table-wrap' }, [buildTable(cols, rows)]);
      holder.appendChild(table);
      holder.appendChild(el('p', { class: 'page-desc', text: '同分同名次，其后名次不跳号。' }));
      if (window.ZHCharts) {
        holder.insertBefore(el('div', { class: 'card' }, [
          el('h3', { class: 'card-title', text: '加权平均分对比' + (rows.length > 10 ? ' · 前 10 条' : '') }),
          window.ZHCharts.horizontalBars(rows.slice(0, 10))
        ]), table);
      }
    }).catch(function (err) {
      holder.appendChild(el('div', { class: 'empty', text: err.message }));
    });
  }

  function runGpa() {
    if (!state.stats.studentId) {
      holder.appendChild(el('div', { class: 'empty', text: '请选择学生查看 GPA' }));
      return;
    }
    api(withTerm('/api/stats/student/' + state.stats.studentId)).then(function (d) {
      holder.appendChild(statCards([
        { label: '学生', value: d.name },
        { label: '学号', value: d.student_no },
        { label: '加权平均分', value: fmt2(d.weighted_average) },
        { label: 'GPA', value: fmt2(d.gpa) }
      ]));
    }).catch(function (err) {
      holder.appendChild(el('div', { class: 'empty', text: err.message }));
    });
  }
}

/* ==========================================================================
   报表导出
   ========================================================================== */

function renderExports(root) {
  root.appendChild(pageHead('报表导出', '导出结果为浏览器可直接打开的 HTML / CSV 文件'));

  /* FR-23：学期只影响导出内容与文件名后缀，选"全部学期"时文件名与以前完全一致 */
  var termSel = selectEl([{ value: '', text: '全部学期' }], state.exports.term || '',
    { style: 'width:180px' });
  root.appendChild(el('div', { class: 'toolbar' }, [termSel]));

  var holder = el('div');
  root.appendChild(holder);

  Promise.all([fetchAll('/api/students'), fetchAll('/api/courses'), fetchAll('/api/classes')])
    .then(function (res) {
      var seen = {};
      clear(termSel);
      termSel.appendChild(el('option', { text: '全部学期', attrs: { value: '' } }));
      res[1].items.forEach(function (c) {
        if (!c.term || seen[c.term]) { return; }
        seen[c.term] = 1;
        var o = el('option', { text: c.term });
        o.value = c.term;
        termSel.appendChild(o);
      });
      termSel.value = state.exports.term || '';

      holder.appendChild(exportCard('学生成绩单', '生成 HTML 成绩单，含各课程成绩、加权平均分与 GPA',
        res[0].items, 'student_no', 'name', 'id', '/api/export/student/'));
      holder.appendChild(exportCard('课程成绩表', '生成 CSV，按总评降序，列为学号、姓名、平时、期末、总评、等级',
        res[1].items, 'course_no', 'name', 'id', '/api/export/course/'));
      holder.appendChild(exportCard('班级排名表', '生成 HTML 排名表，按加权平均分降序',
        res[2].items, 'name', 'major', 'id', '/api/export/class/'));
    })
    .catch(function (err) {
      holder.appendChild(el('div', { class: 'empty', text: '下拉数据加载失败：' + err.message }));
    });

  termSel.addEventListener('change', function () {
    state.exports.term = termSel.value;
    navigate('exports');
  });

  function exportCard(title, desc, items, codeKey, nameKey, idKey, endpoint) {
    var sel = selectEl([{ value: 0, text: '请选择' }], 0, { style: 'width:260px' });
    items.forEach(function (it) {
      var o = el('option', { text: it[codeKey] + (it[nameKey] ? ' ' + it[nameKey] : '') });
      o.value = String(it[idKey]);
      sel.appendChild(o);
    });

    var btn = el('button', {
      class: 'btn btn-primary', text: '导出', attrs: { type: 'button' },
      on: {
        click: function () {
          var id = parseInt(sel.value, 10) || 0;
          if (!id) { toast('请先选择要导出的对象', 'error'); return; }
          btn.disabled = true;
          btn.textContent = '处理中…';
          var url = endpoint + id;
          if (state.exports.term) {
            url += '?term=' + encodeURIComponent(state.exports.term);
          }
          api(url, { method: 'POST' }).then(function (d) {
            btn.disabled = false;
            btn.textContent = '导出';
            toast('已生成 ' + d.filename, 'ok');
            var card = btn.closest('.card');
            var old = card.querySelector('.export-link');
            if (old) { old.parentNode.removeChild(old); }
            var link = el('p', { class: 'export-link' }, [
              el('span', { class: 'muted', text: '生成文件：' }),
              el('a', {
                text: d.filename, attrs: { href: d.url, target: '_blank', rel: 'noopener' }
              })
            ]);
            card.appendChild(link);
          }).catch(function (err) {
            btn.disabled = false;
            btn.textContent = '导出';
            showError(err);
          });
        }
      }
    });

    return el('div', { class: 'card' }, [
      el('h3', { class: 'card-title', text: title }),
      el('p', { class: 'page-desc', text: desc }),
      el('div', { class: 'toolbar', style: 'margin-top:16px' }, [sel, btn])
    ]);
  }
}

/* ==========================================================================
   系统日志
   ========================================================================== */

function renderLogs(root) {
  root.appendChild(pageHead('系统日志', '来源 data/audit.log，按时间倒序；可筛选、分页、导出 CSV'));

  state.logs = state.logs || { page: 1, action: '', actor: '', from: '', to: '' };

  var actionIn = inputEl('text', state.logs.action, { placeholder: '动作，如 LOGIN', style: 'width:150px' });
  var actorIn = inputEl('text', state.logs.actor, { placeholder: '操作者，如 admin', style: 'width:150px' });
  var fromIn = inputEl('date', state.logs.from, { style: 'width:150px' });
  var toIn = inputEl('date', state.logs.to, { style: 'width:150px' });
  var queryBtn = el('button', {
    class: 'btn btn-primary', text: '查询', attrs: { type: 'button' },
    on: { click: function () { applyFilter(); } }
  });
  var resetBtn = el('button', {
    class: 'btn', text: '重置', attrs: { type: 'button' },
    on: {
      click: function () {
        state.logs = { page: 1, action: '', actor: '', from: '', to: '' };
        navigate('logs');
      }
    }
  });
  var exportBtn = el('button', {
    class: 'btn', text: '导出 CSV', attrs: { type: 'button' },
    on: { click: function () { exportCsv(); } }
  });

  [actionIn, actorIn, fromIn, toIn].forEach(function (n) {
    n.addEventListener('keydown', function (e) {
      if (e.key === 'Enter') { e.preventDefault(); applyFilter(); }
    });
  });

  root.appendChild(el('div', { class: 'toolbar' }, [
    el('span', { class: 'muted', text: '动作' }), actionIn,
    el('span', { class: 'muted', text: '操作者' }), actorIn,
    el('span', { class: 'muted', text: '从' }), fromIn,
    el('span', { class: 'muted', text: '到' }), toIn,
    queryBtn, resetBtn, exportBtn
  ]));

  var holder = el('div');
  root.appendChild(holder);

  function query() {
    var q = '?page=' + state.logs.page + '&page_size=20';
    if (state.logs.action) { q += '&action=' + encodeURIComponent(state.logs.action); }
    if (state.logs.actor) { q += '&actor=' + encodeURIComponent(state.logs.actor); }
    if (state.logs.from) { q += '&from=' + encodeURIComponent(state.logs.from); }
    if (state.logs.to) { q += '&to=' + encodeURIComponent(state.logs.to); }
    return q;
  }

  function applyFilter() {
    state.logs.action = actionIn.value.trim();
    state.logs.actor = actorIn.value.trim();
    state.logs.from = fromIn.value;
    state.logs.to = toIn.value;
    state.logs.page = 1;
    load();
  }

  function load() {
    clear(holder);
    holder.appendChild(el('div', { class: 'table-wrap' }, [
      el('table', { class: 'data' }, [el('thead', {}, [el('tr', {}, [el('th', { text: '加载中…' })])])])
    ]));
    api('/api/logs' + query()).then(function (d) {
      clear(holder);
      var cols = [
        { label: '时间', cls: 'mono', render: function (r) { return r.time; } },
        { label: '操作者', cls: 'mono', render: function (r) { return r.actor; } },
        { label: '动作', render: function (r) { return el('span', { class: 'tag tag-blue', text: r.action }); } },
        { label: '详情', render: function (r) { return r.detail; } }
      ];
      holder.appendChild(el('div', { class: 'table-wrap' }, [buildTable(cols, d.items)]));
      holder.appendChild(pager(d.total, d.page, function (pg) {
        state.logs.page = pg;
        load();
      }));
    }).catch(function (err) {
      clear(holder);
      holder.appendChild(el('div', { class: 'empty', text: '加载失败：' + err.message }));
    });
  }

  /* 导出的 CSV 要带 token，所以走 XHR 取 blob 再点下载，不能直接开链接 */
  function exportCsv() {
    var q = query().replace(/&page=[^&]*/, '').replace('?page=' + state.logs.page + '&page_size=20', '?');
    fetch('/api/logs/export' + q, { headers: { Authorization: 'Bearer ' + state.token } })
      .then(function (res) { return res.blob(); })
      .then(function (blob) {
        var url = URL.createObjectURL(blob);
        var a = el('a', { attrs: { href: url, download: 'audit_log.csv' } });
        document.body.appendChild(a);
        a.click();
        document.body.removeChild(a);
        setTimeout(function () { URL.revokeObjectURL(url); }, 2000);
        toast('已导出 audit_log.csv', 'ok');
      })
      .catch(function (err) { showError(err); });
  }

  load();
}

/* ==========================================================================
   备份与恢复（FR-26）：展示 .bak 快照，可一键回滚到上一版
   ========================================================================== */

function renderBackup(root) {
  root.appendChild(pageHead('备份恢复',
    '每次保存都会把上一版写成 .bak；恢复即用 .bak 覆盖当前五张表'));

  var holder = el('div');
  root.appendChild(holder);

  function load() {
    clear(holder);
    api('/api/backup/status').then(function (d) {
      var cols = [
        { label: '文件', cls: 'mono', render: function (r) { return r.file; } },
        {
          label: '快照时间', cls: 'mono', render: function (r) {
            return r.exists ? r.time : '（无备份）';
          }
        },
        {
          label: '大小', cls: 'num', render: function (r) {
            return r.exists ? (r.size + ' 字节') : '—';
          }
        }
      ];
      holder.appendChild(el('div', { class: 'table-wrap' }, [buildTable(cols, d.items)]));

      var btn = el('button', {
        class: 'btn btn-danger', text: '从备份恢复', attrs: { type: 'button' },
        on: { click: confirmRestore }
      });
      holder.appendChild(el('div', { class: 'toolbar', style: 'margin-top:16px' }, [btn]));
      holder.appendChild(el('p', {
        class: 'page-desc',
        text: '恢复前会先把当前状态再存一次，所以恢复操作本身也可被覆盖回来；恢复后需重新登录。'
      }));
    }).catch(function (err) {
      holder.appendChild(el('div', { class: 'empty', text: '加载失败：' + err.message }));
    });
  }

  function confirmRestore() {
    openModal({
      title: '从备份恢复',
      body: el('p', {
        class: 'muted',
        text: '将用 .bak 覆盖当前五张表，恢复后本页会退出登录。确认继续？'
      }),
      buttons: [
        { text: '取消', onClick: function (close) { close(); } },
        {
          text: '确认恢复', class: 'btn-danger',
          onClick: function (close, btn) {
            btn.disabled = true;
            btn.textContent = '恢复中…';
            api('/api/backup/restore', { method: 'POST', body: { confirm: 'RESTORE' } })
              .then(function () {
                close();
                toast('已从备份恢复，请重新登录', 'ok');
                /* 恢复后表结构与会话都变了，直接回登录页最稳妥 */
                setTimeout(function () {
                  clearSession();
                  showLogin();
                  toast('已退出登录，请用恢复后的账号重新登录', 'ok');
                }, 800);
              })
              .catch(function (err) {
                btn.disabled = false;
                btn.textContent = '确认恢复';
                showError(err);
              });
          }
        }
      ]
    });
  }

  load();
}

function renderPassword(root) {
  root.appendChild(pageHead('修改口令', '新口令至少 6 位，修改后需要重新登录'));

  var form = el('form', { class: 'card', attrs: { novalidate: 'novalidate', style: 'max-width:480px' } });
  var oldF = fieldWrap('当前口令', inputEl('password', '', { maxlength: '63' }), true);
  var newF = fieldWrap('新口令', inputEl('password', '', { maxlength: '63' }), true);
  var confirmF = fieldWrap('确认新口令', inputEl('password', '', { maxlength: '63' }), true);
  var globalErr = el('p', { class: 'form-error' });
  var submit = el('button', { class: 'btn btn-primary', text: '保存新口令', attrs: { type: 'submit' } });

  [oldF, newF, confirmF].forEach(function (f) { form.appendChild(f.wrap); });
  form.appendChild(globalErr);
  form.appendChild(submit);

  newF.input.addEventListener('blur', function () {
    if (newF.input.value && newF.input.value.length < 6) {
      setFieldError(newF, '新口令至少 6 位');
    } else { setFieldError(newF, ''); }
  });
  confirmF.input.addEventListener('blur', function () {
    if (confirmF.input.value && confirmF.input.value !== newF.input.value) {
      setFieldError(confirmF, '两次输入的新口令不一致');
    } else { setFieldError(confirmF, ''); }
  });

  form.addEventListener('submit', function (e) {
    e.preventDefault();
    globalErr.textContent = '';
    var o = oldF.input.value;
    var n = newF.input.value;
    var c = confirmF.input.value;
    var ok = true;

    if (!o) { setFieldError(oldF, '请输入当前口令'); ok = false; } else { setFieldError(oldF, ''); }
    if (n.length < 6) { setFieldError(newF, '新口令至少 6 位'); ok = false; } else { setFieldError(newF, ''); }
    if (n !== c) { setFieldError(confirmF, '两次输入的新口令不一致'); ok = false; } else { setFieldError(confirmF, ''); }
    if (!ok) { return; }

    submit.disabled = true;
    submit.textContent = '处理中…';
    api('/api/password', { method: 'POST', body: { old_password: o, new_password: n, confirm: c } })
      .then(function () {
        submit.disabled = false;
        submit.textContent = '保存新口令';
        clearSession();
        showLogin();
        toast('口令已修改，请用新口令重新登录', 'ok');
      })
      .catch(function (err) {
        submit.disabled = false;
        submit.textContent = '保存新口令';
        if (err.code === 'AUTH') { setFieldError(oldF, err.message); }
        else { globalErr.textContent = err.message; }
      });
  });

  root.appendChild(form);
}

/* ==========================================================================
   教师视角（只读工作台）
   ========================================================================== */

function renderTeacher(root) {
  root.appendChild(pageHead('教师工作台', '管理本人任教课程的成绩，并查看任教学生信息'));

  var holder = el('div');
  root.appendChild(holder);
  holder.appendChild(el('div', { class: 'empty', text: '加载中…' }));

  function stat(label, value) {
    return el('div', { class: 'stat-card' }, [
      el('div', { class: 'stat-label', text: label }),
      el('div', { class: 'stat-value', text: value })
    ]);
  }

  api('/api/teacher/overview').then(function (d) {
    clear(holder);
    holder.appendChild(el('div', {
      class: 'notice',
      text: '当前教师：' + d.teacher + '。仅显示和管理本人任教的课程与成绩，并可查看任教学生信息；其他管理功能请联系管理员。'
    }));
    holder.appendChild(el('div', { class: 'stat-grid' }, [
      stat('任教课程', String(d.total_courses) + ' 门'),
      stat('成绩记录', String(d.total_scores) + ' 条')
    ]));

    if (!d.courses.length) {
      holder.appendChild(el('div', {
        class: 'empty',
        text: '暂无任教课程。请联系管理员核对课程中的任课教师姓名。'
      }));
      return;
    }

    d.courses.forEach(function (entry) {
      var c = entry.course;
      var st = entry.stats;
      var card = el('section', { class: 'card teacher-course' });
      card.appendChild(el('div', { class: 'teacher-course-head' }, [
        el('h3', { class: 'card-title', text: c.course_no + ' · ' + c.name }),
        el('span', { class: 'tag tag-blue', text: c.term })
      ]));
      card.appendChild(el('p', {
        class: 'teacher-meta',
        text: '任课教师：' + c.teacher + '　学分：' + fmt1(c.credit) + '　学时：' + c.hours +
          '　类别：' + c.category_text
      }));

      if (st) {
        card.appendChild(el('div', { class: 'stat-grid' }, [
          stat('有效成绩', String(st.count) + ' 条'),
          stat('平均分', fmt2(st.average)),
          stat('及格率', st.pass_rate_text),
          stat('最高分', fmt1(st.highest)),
          stat('最低分', fmt1(st.lowest))
        ]));
        if (window.ZHCharts) {
          card.appendChild(el('div', { class: 'teacher-chart' }, [
            el('h4', { text: '总评分数段分布' }),
            window.ZHCharts.bar(st.distribution, st.distribution_labels)
          ]));
        }
      } else {
        card.appendChild(el('div', { class: 'notice warn', text: '这门课还没有可统计的成绩。' }));
      }

      var cols = [
        { label: '学号', cls: 'mono', render: function (r) { return r.student_no; } },
        { label: '姓名', render: function (r) { return r.student_name; } },
        { label: '平时', cls: 'num', render: function (r) { return fmt1(r.usual); } },
        { label: '期末', cls: 'num', render: function (r) { return fmt1(r.exam); } },
        { label: '总评', cls: 'num', render: function (r) { return scoreTotalText(r); } },
        { label: '等级 / 状态', render: function (r) { return tagFor(r.grade); } }
      ];
      if (entry.scores.length) {
        card.appendChild(el('div', { class: 'table-wrap' }, [buildTable(cols, entry.scores)]));
        card.appendChild(el('p', { class: 'page-desc', text: '共 ' + entry.scores.length + ' 条成绩记录。' }));
      } else {
        card.appendChild(el('p', { class: 'muted', text: '暂无成绩记录。' }));
      }
      holder.appendChild(card);
    });
  }).catch(function (err) {
    clear(holder);
    holder.appendChild(el('div', { class: 'empty', text: '加载失败：' + err.message }));
  });
}

function renderTeacherStudents(root) {
  root.appendChild(pageHead('学生信息', '只读查看本人任教课程中的学生信息'));
  var search = inputEl('search', state.teacherStudents.keyword,
    { placeholder: '按学号或姓名搜索，回车确认' });
  var searchBtn = el('button', {
    class: 'btn btn-primary', text: '搜索', attrs: { type: 'button' },
    on: { click: function () { submitSearch(); } }
  });
  var clearBtn = el('button', {
    class: 'btn btn-sm', text: '清空', attrs: { type: 'button' },
    on: { click: function () { search.value = ''; state.teacherStudents.keyword = ''; state.teacherStudents.page = 1; load(); } }
  });
  search.addEventListener('keydown', function (e) {
    if (e.key === 'Enter') { e.preventDefault(); submitSearch(); }
  });
  function submitSearch() {
    state.teacherStudents.keyword = search.value.trim();
    state.teacherStudents.page = 1;
    load();
  }
  root.appendChild(el('div', { class: 'toolbar' }, [search, searchBtn, clearBtn]));

  var holder = el('div');
  root.appendChild(holder);
  function load() {
    clear(holder);
    holder.appendChild(el('div', { class: 'empty', text: '加载中…' }));
    var path = '/api/teacher/students?keyword=' + encodeURIComponent(state.teacherStudents.keyword) +
      '&page=' + state.teacherStudents.page;
    api(path).then(function (d) {
      clear(holder);
      var cols = [
        { label: '学号', cls: 'mono', render: function (r) { return r.student_no; } },
        { label: '姓名', render: function (r) { return r.name; } },
        { label: '性别', render: function (r) { return r.gender || '—'; } },
        { label: '班级', render: function (r) { return r.class_name || '—'; } },
        { label: '入学年份', render: function (r) { return r.admission_year || '—'; } },
        { label: '手机', render: function (r) { return r.phone || '—'; } },
        { label: '邮箱', render: function (r) { return r.email || '—'; } },
        { label: '状态', render: function (r) {
          var status = r.status;
          if (status === 1 || status === '1') { status = '正常'; }
          else if (status === 0 || status === '0') { status = '停用'; }
          return status || '—';
        } }
      ];
      holder.appendChild(el('div', { class: 'table-wrap' }, [buildTable(cols, d.items || [])]));
      if (typeof d.total === 'number' && typeof d.page === 'number') {
        holder.appendChild(pager(d.total, d.page, function (p) {
          state.teacherStudents.page = p;
          load();
        }));
      }
    }).catch(function (err) {
      clear(holder);
      holder.appendChild(el('div', { class: 'empty', text: '加载失败：' + err.message }));
    });
  }
  load();
}

/* ==========================================================================
   学生视角
   ========================================================================== */

function myStudentId() {
  return state.user ? state.user.ref_id : 0;
}

function renderMyInfo(root) {
  root.appendChild(pageHead('我的信息', '学生账号只能查看本人数据'));

  var holder = el('div');
  root.appendChild(holder);
  var id = myStudentId();

  Promise.all([
    api('/api/students/' + id),
    api('/api/stats/student/' + id).catch(function () { return null; })
  ]).then(function (res) {
    var s = res[0];
    var g = res[1];
    var card = el('div', { class: 'card' }, [el('h3', { class: 'card-title', text: '基本信息' })]);
    var rows = [
      ['学号', s.student_no], ['姓名', s.name], ['性别', s.gender],
      ['班级', s.class_name || '—'], ['入学年份', String(s.enroll_year)],
      ['手机', s.phone || '—'], ['邮箱', s.email || '—'],
      ['状态', s.active === 1 ? '在读' : '离校']
    ];
    var table = el('table', { class: 'data' });
    var tbody = el('tbody');
    rows.forEach(function (r) {
      var tr = el('tr');
      tr.appendChild(el('td', { class: 'muted', text: r[0], attrs: { style: 'width:160px' } }));
      tr.appendChild(el('td', { text: r[1] }));
      tbody.appendChild(tr);
    });
    table.appendChild(tbody);
    card.appendChild(el('div', { class: 'table-wrap', style: 'max-height:none' }, [table]));
    holder.appendChild(card);

    if (g) {
      holder.appendChild(el('div', { class: 'stat-grid' }, [
        el('div', { class: 'stat-card' }, [
          el('div', { class: 'stat-label', text: '加权平均分' }),
          el('div', { class: 'stat-value', text: fmt2(g.weighted_average) })
        ]),
        el('div', { class: 'stat-card' }, [
          el('div', { class: 'stat-label', text: 'GPA' }),
          el('div', { class: 'stat-value', text: fmt2(g.gpa) })
        ])
      ]));
    } else {
      holder.appendChild(el('div', { class: 'notice warn', text: '暂无成绩记录，因此还没有加权平均分与 GPA。' }));
    }
  }).catch(function (err) {
    holder.appendChild(el('div', { class: 'empty', text: '加载失败：' + err.message }));
  });
}

function renderMyScores(root) {
  root.appendChild(pageHead('我的成绩', '按课程号排序，总评与等级由服务端计算'));

  var holder = el('div');
  root.appendChild(holder);

  api('/api/scores?student_id=' + myStudentId()).then(function (d) {
    var cols = [
      { label: '课程号', cls: 'mono', render: function (r) { return r.course_no; } },
      { label: '课程名', render: function (r) { return r.course_name; } },
      { label: '学分', cls: 'num', render: function (r) { return fmt1(r.credit); } },
      { label: '平时', cls: 'num', render: function (r) { return fmt1(r.usual); } },
      { label: '期末', cls: 'num', render: function (r) { return fmt1(r.exam); } },
      { label: '总评', cls: 'num', render: function (r) { return scoreTotalText(r); } },
      { label: '等级', render: function (r) { return tagFor(r.grade); } },
      {
        label: '操作', cls: 'actions', render: function (r) {
          return el('button', {
            class: 'link-btn', text: '历史', attrs: { type: 'button' },
            on: { click: function () { historyDialog(r); } }
          });
        }
      }
    ];
    holder.appendChild(el('div', { class: 'table-wrap' }, [buildTable(cols, d.items)]));
    holder.appendChild(el('p', { class: 'page-desc', text: '共 ' + d.total + ' 条成绩记录。' }));
  }).catch(function (err) {
    holder.appendChild(el('div', { class: 'empty', text: '加载失败：' + err.message }));
  });
}

function renderMyStats(root) {
  root.appendChild(pageHead('我的统计', 'GPA、挂科数与学分，均由服务端按 BR-10 与学业概览口径计算'));

  state.stats = state.stats || {};
  state.stats.term = state.stats.term || '';

  var termSel = selectEl([{ value: '', text: '全部学期' }], state.stats.term, { style: 'width:180px' });
  root.appendChild(el('div', { class: 'toolbar' }, [
    el('span', { class: 'muted', text: '学期' }), termSel
  ]));

  var holder = el('div');
  root.appendChild(holder);

  fetchAll('/api/courses').then(function (d) {
    var seen = {};
    clear(termSel);
    termSel.appendChild(el('option', { text: '全部学期', attrs: { value: '' } }));
    d.items.forEach(function (c) {
      if (!c.term || seen[c.term]) { return; }
      seen[c.term] = 1;
      var o = el('option', { text: c.term });
      o.value = c.term;
      termSel.appendChild(o);
    });
    termSel.value = state.stats.term;
  }).catch(function () { /* 学期选项失败不阻塞 */ });

  termSel.addEventListener('change', function () {
    state.stats.term = termSel.value;
    load();
  });

  function load() {
    clear(holder);
    var q = '/api/stats/overview/' + myStudentId() +
      (state.stats.term ? '?term=' + encodeURIComponent(state.stats.term) : '');

    api(q).then(function (d) {
      holder.appendChild(el('div', { class: 'stat-grid' }, [
        card('加权平均分', fmt2(d.weighted_average)),
        card('GPA', fmt2(d.gpa)),
        card('已修学分', fmt1(d.credits_earned) + ' / ' + fmt1(d.credits_total)),
        card('班内名次', d.rank ? (d.rank + ' / ' + d.class_size) : '—'),
        card('挂科数', String(d.failed))
      ]));
      if (d.failed > 0) {
        holder.appendChild(el('div', {
          class: 'notice', attrs: { style: 'border-left:3px solid #dc2626' },
          text: '预警：' + d.warning + '，请及时联系任课教师或辅导员。'
        }));
      } else {
        holder.appendChild(el('div', { class: 'notice', text: d.warning }));
      }
      holder.appendChild(el('p', {
        class: 'page-desc',
        text: '挂科数只统计「正常」状态且总评低于 60 的课程；缓考与免修不计入任何指标。'
      }));
    }).catch(function (err) {
      holder.appendChild(el('div', { class: 'empty', text: err.message }));
    });
  }

  function card(label, value) {
    return el('div', { class: 'stat-card' }, [
      el('div', { class: 'stat-label', text: label }),
      el('div', { class: 'stat-value', text: value })
    ]);
  }

  load();
}

/* ==========================================================================
   改分历史（FR-24）
   ========================================================================== */

function historyDialog(row) {
  var q = '/api/scores/history?student_no=' + encodeURIComponent(row.student_no) +
    '&course_no=' + encodeURIComponent(row.course_no);

  api(q).then(function (d) {
    var body;
    if (!d.items.length) {
      body = el('p', { class: 'muted', text: '这条成绩还没有修改记录。' });
    } else {
      var cols = [
        { label: '时间', cls: 'mono', render: function (r) { return r.time; } },
        { label: '操作者', cls: 'mono', render: function (r) { return r.actor || '—'; } },
        {
          label: '动作', render: function (r) {
            return el('span', {
              class: 'tag ' + (r.action === 'CREATE' ? 'tag-green' : 'tag-orange'),
              text: r.action === 'CREATE' ? '首次录入' : '修改'
            });
          }
        },
        {
          label: '原值', render: function (r) {
            if (!r.old_exists) { return '—'; }
            if (r.old_status && r.old_status !== '正常') { return r.old_status; }
            return fmt1(r.old_usual) + ' / ' + fmt1(r.old_exam);
          }
        },
        {
          label: '新值', render: function (r) {
            if (r.new_status && r.new_status !== '正常') { return r.new_status; }
            return fmt1(r.new_usual) + ' / ' + fmt1(r.new_exam);
          }
        }
      ];
      body = el('div', { class: 'table-wrap' }, [buildTable(cols, d.items)]);
    }
    openModal({
      title: row.student_no + ' · ' + row.course_no + ' 的改分历史',
      wide: true,
      body: body,
      buttons: [{ text: '关闭', class: '', onClick: function (close) { close(); } }]
    });
  }).catch(showError);
}

/* ==========================================================================
   快速导入（CSV / TSV / XLSX）
   --------------------------------------------------------------------------
   解析放在浏览器：xlsx 本质是 ZIP + XML，用浏览器自带的 DecompressionStream
   和 DOMParser 就能解，不引任何第三方库（项目要求零依赖）。
   校验与写盘放在服务端：后端只接收标准化后的行数据，规则仍以服务层为准。
   ========================================================================== */

var IMPORT_LIMIT = { bytes: 5 * 1024 * 1024, rows: 5000, cols: 20, batch: 200 };

var HEADER_ALIAS = {
  students: {
    student_no: ['学号', '学生学号', '学籍号', '编号', 'student_no', 'studentno', 'no'],
    name: ['姓名', '名字', '学生姓名', 'name'],
    gender: ['性别', 'gender', 'sex'],
    class_name: ['班级', '班级名', '所属班级', '行政班', 'class', 'class_name', 'classname'],
    enroll_year: ['入学年份', '入学年', '年级', 'enroll_year', 'year'],
    phone: ['手机', '手机号', '电话', '联系电话', 'phone', 'mobile', 'tel'],
    email: ['邮箱', '电子邮件', 'email', 'mail'],
    active: ['状态', '在读状态', 'active', 'status']
  },
  scores: {
    student_no: ['学号', '学生学号', 'student_no', 'studentno'],
    course_no: ['课程号', '课程编号', '课号', 'course_no', 'courseno'],
    usual: ['平时', '平时分', '平时成绩', '平时分数', 'usual', 'regular'],
    exam: ['期末', '期末分', '期末成绩', '期末考试', 'exam'],
    status: ['状态', '成绩状态', 'status']
  },
  courses: {
    course_no: ['课程号', '课程编号', '课号', 'course_no', 'courseno'],
    name: ['课程名', '课程名称', 'name'],
    credit: ['学分', 'credit'],
    hours: ['学时', 'hours'],
    term: ['学期', '开课学期', 'term'],
    teacher: ['教师', '任课教师', 'teacher'],
    category: ['类别', '课程类别', '必修/选修', 'category']
  },
  classes: {
    name: ['班级', '班级名', '班级名称', 'name'],
    major: ['专业', 'major'],
    grade_year: ['年级', '入学年份', 'grade_year', 'year'],
    advisor: ['班主任', '辅导员', 'advisor']
  }
};

var FIELD_LABEL = {
  student_no: '学号', name: '姓名', gender: '性别', class_name: '班级',
  enroll_year: '入学年份', phone: '手机', email: '邮箱', active: '状态',
  course_no: '课程号', usual: '平时分', exam: '期末分', status: '状态',
  credit: '学分', hours: '学时', term: '学期', teacher: '教师', category: '类别',
  major: '专业', grade_year: '年级', advisor: '班主任'
};

var REQUIRED_FIELDS = {
  students: ['student_no', 'name', 'gender', 'class_name'],
  scores: ['student_no', 'course_no', 'usual', 'exam'],
  courses: ['course_no', 'name', 'credit'],
  classes: ['name']
};

var ENTITY_LABEL = { students: '学生', scores: '成绩', courses: '课程', classes: '班级' };

/* ---------- 文本解码与分隔符 ---------- */

function decodeImportText(buf) {
  var bytes = new Uint8Array(buf);

  if (bytes.length >= 3 && bytes[0] === 0xEF && bytes[1] === 0xBB && bytes[2] === 0xBF) {
    return new TextDecoder('utf-8').decode(bytes.subarray(3));
  }
  try {
    return new TextDecoder('utf-8', { fatal: true }).decode(bytes);
  } catch (e) {
    try {
      return new TextDecoder('gbk').decode(bytes);      /* Excel 另存的 CSV 常是 GBK */
    } catch (e2) {
      return new TextDecoder('utf-8').decode(bytes);
    }
  }
}

function detectDelimiter(text) {
  var firstLine = text.split(/\r?\n/)[0] || '';
  var counts = { ',': 0, ';': 0, '\t': 0 };
  var inQuotes = false;
  var i;

  for (i = 0; i < firstLine.length; i++) {
    var ch = firstLine[i];
    if (ch === '"') { inQuotes = !inQuotes; }
    else if (!inQuotes && counts[ch] !== undefined) { counts[ch]++; }
  }
  var best = ',';
  var max = -1;
  Object.keys(counts).forEach(function (k) {
    if (counts[k] > max) { max = counts[k]; best = k; }
  });
  return best;
}

/* 支持引号包裹、双引号转义、CRLF */
function parseDelimited(text, delim) {
  var rows = [];
  var row = [];
  var cell = '';
  var inQuotes = false;
  var i;

  for (i = 0; i < text.length; i++) {
    var ch = text[i];

    if (inQuotes) {
      if (ch === '"') {
        if (text[i + 1] === '"') { cell += '"'; i++; }
        else { inQuotes = false; }
      } else { cell += ch; }
      continue;
    }
    if (ch === '"') { inQuotes = true; }
    else if (ch === delim) { row.push(cell); cell = ''; }
    else if (ch === '\n') { row.push(cell); rows.push(row); row = []; cell = ''; }
    else if (ch !== '\r') { cell += ch; }
  }
  if (cell !== '' || row.length) { row.push(cell); rows.push(row); }
  return rows;
}

/* ---------- XLSX：ZIP 目录 + 共享字符串 + 第一张表 ---------- */

function zipFindEOCD(dv, u8) {
  var min = Math.max(0, u8.length - 65558);
  var i;

  for (i = u8.length - 22; i >= min; i--) {
    if (dv.getUint32(i, true) === 0x06054b50) { return i; }
  }
  return -1;
}

async function xlsxReadEntry(u8, dv, info) {
  var lo = info.localOff;

  if (dv.getUint32(lo, true) !== 0x04034b50) {
    throw new Error('xlsx 内部结构损坏（本地头无效）');
  }
  var nameLen = dv.getUint16(lo + 26, true);
  var extraLen = dv.getUint16(lo + 28, true);
  var start = lo + 30 + nameLen + extraLen;
  var data = u8.subarray(start, start + info.compSize);

  if (info.method === 0) {
    return new TextDecoder('utf-8').decode(data);
  }
  if (info.method !== 8) {
    throw new Error('xlsx 使用了不支持的压缩方式（' + info.method + '）');
  }
  if (typeof DecompressionStream === 'undefined') {
    throw new Error('当前浏览器不支持解压 xlsx，请用 Chrome/Edge 103+ 打开，或把文件另存为 CSV');
  }
  var stream = new Blob([data]).stream().pipeThrough(new DecompressionStream('deflate-raw'));
  var out = await new Response(stream).arrayBuffer();
  return new TextDecoder('utf-8').decode(out);
}

function colIndexFromRef(ref) {
  var letters = String(ref || '').replace(/[^A-Za-z]/g, '').toUpperCase();
  var n = 0;
  var i;

  for (i = 0; i < letters.length; i++) {
    n = n * 26 + (letters.charCodeAt(i) - 64);
  }
  return n - 1;
}

async function parseXlsx(buf) {
  var u8 = new Uint8Array(buf);
  var dv = new DataView(buf);
  var eocd = zipFindEOCD(dv, u8);

  if (eocd < 0) { throw new Error('不是有效的 xlsx 文件（找不到 ZIP 目录）'); }

  var count = dv.getUint16(eocd + 10, true);
  var off = dv.getUint32(eocd + 16, true);
  var files = {};
  var i;

  for (i = 0; i < count; i++) {
    if (dv.getUint32(off, true) !== 0x02014b50) { break; }
    var method = dv.getUint16(off + 10, true);
    var compSize = dv.getUint32(off + 20, true);
    var nameLen = dv.getUint16(off + 28, true);
    var extraLen = dv.getUint16(off + 30, true);
    var commentLen = dv.getUint16(off + 32, true);
    var localOff = dv.getUint32(off + 42, true);
    var name = new TextDecoder('utf-8').decode(u8.subarray(off + 46, off + 46 + nameLen));

    files[name] = { method: method, compSize: compSize, localOff: localOff };
    off += 46 + nameLen + extraLen + commentLen;
  }

  var parser = new DOMParser();
  var shared = [];

  if (files['xl/sharedStrings.xml']) {
    var sstXml = await xlsxReadEntry(u8, dv, files['xl/sharedStrings.xml']);
    var sstDoc = parser.parseFromString(sstXml, 'application/xml');
    var sis = sstDoc.getElementsByTagName('si');

    for (i = 0; i < sis.length; i++) {
      var ts = sis[i].getElementsByTagName('t');
      var text = '';
      var k;
      for (k = 0; k < ts.length; k++) { text += ts[k].textContent; }
      shared.push(text);
    }
  }

  var sheetName = files['xl/worksheets/sheet1.xml'] ? 'xl/worksheets/sheet1.xml' : null;
  if (!sheetName) {
    Object.keys(files).some(function (n) {
      if (/^xl\/worksheets\/sheet\d+\.xml$/.test(n)) { sheetName = n; return true; }
      return false;
    });
  }
  if (!sheetName) { throw new Error('xlsx 里没找到工作表'); }

  var sheetXml = await xlsxReadEntry(u8, dv, files[sheetName]);
  var doc = parser.parseFromString(sheetXml, 'application/xml');
  var rowNodes = doc.getElementsByTagName('row');
  var rows = [];

  for (i = 0; i < rowNodes.length; i++) {
    var rNode = rowNodes[i];
    var rIdx = parseInt(rNode.getAttribute('r'), 10);
    if (!rIdx || rIdx < 1) { rIdx = rows.length + 1; }
    if (rIdx > IMPORT_LIMIT.rows + 5) { break; }

    var cells = [];
    var cNodes = rNode.getElementsByTagName('c');
    var j;

    for (j = 0; j < cNodes.length; j++) {
      var c = cNodes[j];
      var idx = colIndexFromRef(c.getAttribute('r'));
      if (idx < 0 || idx >= IMPORT_LIMIT.cols) { continue; }

      var t = c.getAttribute('t');
      var vNodes = c.getElementsByTagName('v');
      var val = '';

      if (t === 's') {
        val = (vNodes.length && shared[parseInt(vNodes[0].textContent, 10)]) || '';
      } else if (t === 'inlineStr') {
        var its = c.getElementsByTagName('t');
        var m;
        for (m = 0; m < its.length; m++) { val += its[m].textContent; }
      } else {
        val = vNodes.length ? vNodes[0].textContent : '';
      }
      cells[idx] = val;
    }
    rows[rIdx - 1] = cells;
  }
  return rows;
}

/* ---------- 统一入口 ---------- */

function readFileBuffer(file) {
  return new Promise(function (resolve, reject) {
    var fr = new FileReader();
    fr.onload = function () { resolve(fr.result); };
    fr.onerror = function () { reject(new Error('读取文件失败，可能被其他程序占用')); };
    fr.readAsArrayBuffer(file);
  });
}

function normalizeGrid(rows) {
  var out = [];
  var i;

  for (i = 0; i < rows.length; i++) {
    var arr = Array.isArray(rows[i]) ? rows[i] : [];
    var cells = [];
    var j;
    var empty = true;

    for (j = 0; j < arr.length; j++) {
      var v = (arr[j] === undefined || arr[j] === null) ? '' : String(arr[j]).trim();
      cells.push(v);
      if (v !== '') { empty = false; }
    }
    if (!empty) { out.push(cells); }
  }
  return out;
}

async function parseImportFile(file) {
  var buf;

  if (file.size === 0) { throw new Error('文件是空的，没有可导入的内容'); }
  if (file.size > IMPORT_LIMIT.bytes) {
    throw new Error('文件 ' + (file.size / 1024 / 1024).toFixed(1) + ' MB，超过 5 MB 限制，请拆分后再导入');
  }

  buf = await readFileBuffer(file);
  var head = new Uint8Array(buf, 0, Math.min(2, buf.byteLength));
  var isZip = head.length === 2 && head[0] === 0x50 && head[1] === 0x4B;
  var name = String(file.name || '').toLowerCase();

  if (isZip) {
    return { kind: 'xlsx', rows: await parseXlsx(buf) };
  }
  if (/\.xls$/.test(name)) {
    throw new Error('不支持 .xls 旧格式：请在 Excel 里「另存为」.xlsx 或 .csv 后再导入');
  }
  var text = decodeImportText(buf);
  var delim = /\.tsv$/.test(name) ? '\t' : detectDelimiter(text);
  return { kind: 'text', rows: parseDelimited(text, delim), delimiter: delim };
}

/* ---------- 表头映射 ---------- */

function normHeader(s) {
  return String(s || '').replace(/[\s\u3000]/g, '').replace(/[（）()]/g, '').toLowerCase();
}

function inferEntity(headers) {
  var has = function (list) {
    return headers.some(function (h) {
      return list.some(function (a) { return normHeader(h) === normHeader(a); });
    });
  };

  /* 成绩表：同时有学号列与课程号列；课程表：有学分或学期；班级表：有专业或班主任 */
  if (has(HEADER_ALIAS.scores.student_no) && has(HEADER_ALIAS.scores.course_no)) {
    return 'scores';
  }
  if (has(HEADER_ALIAS.courses.credit) || has(HEADER_ALIAS.courses.term)) {
    return 'courses';
  }
  if (has(HEADER_ALIAS.classes.major) || has(HEADER_ALIAS.classes.advisor)) {
    return 'classes';
  }
  return 'students';
}

function buildMapping(headers, entity) {
  var alias = HEADER_ALIAS[entity];
  var map = {};
  var used = {};
  var i;

  for (i = 0; i < headers.length; i++) {
    var norm = normHeader(headers[i]);
    if (!norm) { continue; }
    Object.keys(alias).forEach(function (field) {
      if (map[field] !== undefined) { return; }
      var hit = alias[field].some(function (a) { return norm === normHeader(a); });
      if (hit) { map[field] = i; used[i] = true; }
    });
  }
  return { map: map, used: used };
}

function mapRecords(rows, headers, map, entity) {
  var out = [];
  var r;

  for (r = 1; r < rows.length; r++) {
    var src = rows[r] || [];
    var obj = { row: r + 1 };           /* 原文件行号：表头算第 1 行 */
    var empty = true;

    Object.keys(map).forEach(function (field) {
      var v = src[map[field]];
      v = (v === undefined || v === null) ? '' : String(v).trim();
      if (v !== '') { empty = false; }
      obj[field] = v;
    });
    if (empty) { continue; }

    if (entity === 'students') {
      if (obj.enroll_year !== undefined && obj.enroll_year !== '') {
        obj.enroll_year = parseInt(obj.enroll_year, 10) || 0;
      }
      if (obj.active !== undefined && obj.active !== '') {
        obj.active = /离校|退学|0$/.test(obj.active) ? 0 : 1;
      }
    } else if (entity === 'scores') {
      obj.usual = obj.usual === '' ? NaN : parseFloat(obj.usual);
      obj.exam = obj.exam === '' ? NaN : parseFloat(obj.exam);
      /* FR-25/31：状态列允许写文字或 0~4 */
      if (obj.status !== undefined && obj.status !== '') {
        var sv = String(obj.status);
        var mapS = { '正常': 0, '缺考': 1, '缓考': 2, '免修': 3, '违纪': 4 };

        if (mapS[sv] !== undefined) { obj.status = mapS[sv]; }
        else { obj.status = parseInt(sv, 10); }
      } else {
        delete obj.status;
      }
    } else if (entity === 'courses') {
      obj.credit = obj.credit === '' ? NaN : parseFloat(obj.credit);
      obj.hours = obj.hours === '' ? 0 : parseInt(obj.hours, 10) || 0;
      obj.category = /选修|2$/.test(String(obj.category || '')) ? 2 : 1;
      if (!obj.teacher) { obj.teacher = ''; }
      if (!obj.term) { obj.term = ''; }
    } else {
      if (obj.grade_year !== undefined && obj.grade_year !== '') {
        obj.grade_year = parseInt(obj.grade_year, 10) || 0;
      }
    }
    out.push(obj);
  }
  return out;
}

/* ---------- 界面 ---------- */

function renderImport(root) {
  var state = {
    file: null,
    rows: null,
    headers: null,
    entity: 'students',
    mapInfo: null,
    records: [],
    strategy: 'skip',
    busy: false,
    done: null,
    errors: [],
    errorTotal: 0,
    kind: ''
  };

  root.appendChild(pageHead('快速导入',
    '支持 CSV / TSV / XLSX，自动识别表头。先整批校验，任一行不合格就整批不写入。'));

  var fileInput = el('input', { attrs: { type: 'file', accept: '.csv,.tsv,.txt,.xlsx,.xls', style: 'display:none' } });
  var body = el('div');
  root.appendChild(fileInput);
  root.appendChild(body);

  fileInput.addEventListener('change', function () {
    if (fileInput.files && fileInput.files[0]) { handleFile(fileInput.files[0]); }
    fileInput.value = '';
  });

  function handleFile(file) {
    state.file = file;
    state.rows = null;
    state.done = null;
    state.errors = [];
    state.errorTotal = 0;
    paint();

    parseImportFile(file).then(function (parsed) {
      var rows = normalizeGrid(parsed.rows);

      if (rows.length < 2) { throw new Error('文件里只有表头，没有数据行'); }
      if (rows.length - 1 > IMPORT_LIMIT.rows) {
        throw new Error('数据 ' + (rows.length - 1) + ' 行，超过 5000 行限制，请拆分后再导入');
      }
      if ((rows[0] || []).length > IMPORT_LIMIT.cols) {
        throw new Error('列数超过 20 列限制，请删掉不需要的列');
      }
      state.kind = parsed.kind;
      state.rows = rows;
      state.headers = rows[0].map(function (h) { return String(h || '').trim(); });
      state.entity = inferEntity(state.headers);
      applyMapping();
      paint();
    }).catch(function (err) {
      state.rows = null;
      state.file = null;
      toast(err.message, 'error');
      paint();
    });
  }

  function applyMapping() {
    state.mapInfo = buildMapping(state.headers, state.entity);
    state.records = mapRecords(state.rows, state.headers, state.mapInfo.map, state.entity);
  }

  function missingFields() {
    var map = state.mapInfo ? state.mapInfo.map : {};
    return REQUIRED_FIELDS[state.entity].filter(function (f) { return map[f] === undefined; });
  }

  function paint() {
    clear(body);
    if (!state.rows) { paintDrop(); return; }
    paintReady();
  }

  function paintDrop() {
    var zone = el('div', { class: 'dropzone' }, [
      el('div', { class: 'dropzone-icon', text: '＋' }),
      el('div', { class: 'dropzone-title', text: '把 Excel / CSV 文件拖到这里' }),
      el('div', { class: 'dropzone-sub', text: '或点击选择文件' }),
      el('div', { class: 'dropzone-hint', text: '支持 .xlsx / .csv / .tsv / .txt　·　单文件 ≤ 5 MB　·　≤ 5000 行　·　≤ 20 列' })
    ]);

    zone.addEventListener('click', function () { fileInput.click(); });
    zone.addEventListener('dragover', function (e) {
      e.preventDefault();
      zone.classList.add('over');
    });
    zone.addEventListener('dragleave', function () { zone.classList.remove('over'); });
    zone.addEventListener('drop', function (e) {
      e.preventDefault();
      zone.classList.remove('over');
      if (e.dataTransfer.files && e.dataTransfer.files[0]) { handleFile(e.dataTransfer.files[0]); }
    });
    body.appendChild(zone);

    body.appendChild(el('div', { class: 'notice' }, [
      el('strong', { text: '两分钟上手：' }),
      document.createTextNode(' 第一行写表头（如 学号、姓名、性别、班级），第二行起写数据；' +
        '系统按表头自动认列，认不出的列会列出来但不会导入。导入前会先整批校验，' +
        '有任意一行不合格就整批取消，不会写坏现有数据。')
    ]));

    body.appendChild(el('div', { class: 'card' }, [
      el('h3', { class: 'card-title', text: '字段对照表' }),
      el('p', { class: 'page-desc', text: '表头写这些名字（或它们的常见别名）即可被自动识别。' }),
      el('div', { class: 'table-wrap', style: 'max-height:none;margin-top:12px' }, [
        buildTable(
          [{ label: '导入内容', render: function (r) { return r.name; } },
           { label: '必填列', render: function (r) { return r.required.join('、'); } },
           { label: '可选列', render: function (r) { return r.optional.length ? r.optional.join('、') : '—'; } }],
          [
            { name: '学生', required: ['学号', '姓名', '性别', '班级'], optional: ['入学年份', '手机', '邮箱', '状态'] },
            { name: '成绩', required: ['学号', '课程号', '平时分', '期末分'], optional: [] }
          ])
      ])
    ]));
  }

  function paintReady() {
    var info = el('div', { class: 'card' }, [
      el('div', { class: 'file-row' }, [
        el('span', { class: 'tag tag-blue', text: state.kind === 'xlsx' ? 'XLSX' : '文本' }),
        el('strong', { text: state.file.name }),
        el('span', { class: 'muted', text: '　' + state.records.length + ' 行数据 / ' + state.headers.length + ' 列' }),
        el('button', {
          class: 'link-btn', text: '重新选择', attrs: { type: 'button' },
          on: { click: function () { fileInput.click(); } }
        })
      ])
    ]);
    body.appendChild(info);

    /* 实体切换：自动判断，但允许手动纠正 */
    var entRow = el('div', { class: 'toolbar' });
    entRow.appendChild(el('span', { class: 'muted', text: '导入到：' }));
    Object.keys(ENTITY_LABEL).forEach(function (k) {
      entRow.appendChild(el('button', {
        class: 'btn btn-sm ' + (state.entity === k ? 'btn-primary' : ''),
        text: ENTITY_LABEL[k] + '表',
        attrs: { type: 'button' },
        on: {
          click: function () {
            if (state.entity === k) { return; }
            state.entity = k;
            applyMapping();
            state.done = null;
            state.errors = [];
            paint();
          }
        }
      }));
    });
    body.appendChild(entRow);

    /* 映射结果 */
    var entityAlias = HEADER_ALIAS[state.entity];
    var mapRowsData = Object.keys(entityAlias).map(function (field) {
      var idx = state.mapInfo.map[field];
      return {
        field: field,
        target: FIELD_LABEL[field],
        column: (idx === undefined) ? '—' : ('第 ' + (idx + 1) + ' 列：' + (state.headers[idx] || '')),
        ok: idx !== undefined,
        required: REQUIRED_FIELDS[state.entity].indexOf(field) >= 0
      };
    });
    var unknown = state.headers.filter(function (h, i) { return h && !state.mapInfo.used[i]; });

    var mapCard = el('div', { class: 'card' }, [
      el('h3', { class: 'card-title', text: '列映射（自动识别）' })
    ]);
    mapCard.appendChild(el('div', { class: 'table-wrap', style: 'max-height:none' }, [
      buildTable(
        [{ label: '目标字段', render: function (r) { return r.target + (r.required ? ' *' : ''); } },
         { label: '对应文件列', render: function (r) { return r.column; } },
         {
           label: '状态', render: function (r) {
             if (r.ok) { return el('span', { class: 'tag tag-green', text: '已识别' }); }
             return r.required
               ? el('span', { class: 'tag tag-red', text: '缺失（必填）' })
               : el('span', { class: 'tag tag-gray', text: '未提供' });
           }
         }],
        mapRowsData)
    ]));
    if (unknown.length) {
      mapCard.appendChild(el('p', { class: 'page-desc', style: 'margin-top:12px' },
        [document.createTextNode('以下列未识别，将被忽略：' + unknown.join('、'))]));
    }
    body.appendChild(mapCard);

    var missing = missingFields();

    /* 重复策略 */
    var stratRow = el('div', { class: 'card' }, [
      el('h3', { class: 'card-title', text: '重复数据怎么处理' })
    ]);
    var opts = [
      { k: 'skip', t: '跳过已存在的记录', d: '只导入新数据，已有的保持不动（默认）' },
      { k: 'update', t: '用文件里的值覆盖', d: '学号（或学号+课程号）相同则更新原有记录' },
      { k: 'abort', t: '遇到重复就整批中止', d: '先查重，有重复一条都不写，适合核对数据' }
    ];
    opts.forEach(function (o) {
      var radio = el('input', { attrs: { type: 'radio', name: 'imp-strategy', value: o.k } });
      radio.checked = (state.strategy === o.k);
      radio.addEventListener('change', function () { state.strategy = o.k; });
      stratRow.appendChild(el('label', { class: 'radio-row' }, [
        radio,
        el('span', {}, [
          el('strong', { text: o.t }),
          el('span', { class: 'muted', text: '　' + o.d })
        ])
      ]));
    });
    body.appendChild(stratRow);

    if (missing.length) {
      body.appendChild(el('div', { class: 'notice warn' }, [
        document.createTextNode('缺少必填列：' + missing.map(function (f) { return FIELD_LABEL[f]; }).join('、') +
          '。请在文件里补上这些列（表头用中文或常见英文名都行），或切换到另一种导入内容后重试。')
      ]));
    }

    /* 进度 */
    if (state.busy) {
      body.appendChild(el('div', { class: 'card' }, [
        el('div', { class: 'progress' }, [
          el('div', { class: 'progress-bar', attrs: { id: 'imp-bar', style: 'width:0%' } })
        ]),
        el('p', { class: 'page-desc', attrs: { id: 'imp-bar-text', style: 'margin-top:8px' }, text: '准备中…' }),
        el('p', { class: 'page-desc', attrs: { id: 'imp-summary' }, text: '' })
      ]));
    }

    /* 错误清单 */
    if (state.errors.length) {
      var errCard = el('div', { class: 'card' }, [
        el('h3', { class: 'card-title', text: '校验未通过（共 ' + (state.errorTotal || state.errors.length) + ' 处）' }),
        el('p', { class: 'page-desc', text: '整批已取消，没有写入任何数据。改完文件后重新选择即可。' })
      ]);
      errCard.appendChild(el('div', { class: 'table-wrap', style: 'max-height:360px;margin-top:12px' }, [
        buildTable(
          [{ label: '行号', cls: 'num', render: function (r) { return r.row; } },
           { label: '字段', render: function (r) { return r.field; } },
           { label: '原因', render: function (r) { return r.message; } }],
          state.errors)
      ]));
      if (state.errorTotal > state.errors.length) {
        errCard.appendChild(el('p', { class: 'page-desc', style: 'margin-top:8px' },
          [document.createTextNode('只显示前 ' + state.errors.length + ' 条。')]));
      }
      body.appendChild(errCard);
    }

    /* 结果 */
    if (state.done) {
      var d = state.done;
      body.appendChild(el('div', { class: 'card' }, [
        el('h3', { class: 'card-title', text: '导入完成' }),
        el('div', { class: 'stat-grid' }, [
          statBox('读入行数', d.total),
          statBox('新增', d.inserted),
          statBox('更新', d.updated),
          statBox('跳过（重复）', d.skipped)
        ]),
        el('div', { class: 'toolbar', style: 'margin-top:16px' }, [
          el('button', {
            class: 'btn btn-primary', text: '去' + (state.entity === 'students' ? '学生管理' : '成绩管理') + '查看',
            attrs: { type: 'button' },
            on: { click: function () { navigate(state.entity === 'students' ? 'students' : 'scores'); } }
          }),
          el('button', {
            class: 'btn', text: '再导入一个文件', attrs: { type: 'button' },
            on: { click: function () { state.rows = null; state.file = null; state.done = null; paint(); } }
          })
        ])
      ]));
    }

    /* 主按钮 */
    var canRun = !state.busy && missing.length === 0 && state.records.length > 0 && !state.done;
    var runBtn = el('button', {
      class: 'btn btn-primary',
      text: state.busy ? '导入中…' : '开始导入',
      attrs: { type: 'button', id: 'imp-run' },
      on: { click: function () { if (canRun) { run(); } } }
    });
    runBtn.disabled = !canRun;

    body.appendChild(el('div', { class: 'toolbar', style: 'margin-top:8px' }, [
      runBtn,
      el('span', { class: 'muted', text: '会先整批校验，通过后自动写入；写入失败会回滚到导入前。' })
    ]));
  }

  function statBox(label, value) {
    return el('div', { class: 'stat-card' }, [
      el('div', { class: 'stat-label', text: label }),
      el('div', { class: 'stat-value', text: String(value) })
    ]);
  }

  function updateProgress(done, total, acc) {
    var bar = document.getElementById('imp-bar');
    var txt = document.getElementById('imp-bar-text');
    var sum = document.getElementById('imp-summary');
    var pct = total ? Math.round(done / total * 100) : 0;

    if (bar) { bar.style.width = pct + '%'; }
    if (txt) { txt.textContent = '已校验 ' + done + ' / ' + total + ' 行（' + pct + '%）'; }
    if (sum) {
      sum.textContent = '预计新增 ' + acc.inserted + '，更新 ' + acc.updated + '，跳过 ' + acc.skipped;
    }
  }

  function run() {
    var records = state.records;
    var total = records.length;
    var idx = 0;
    var acc = { total: 0, duplicate: 0, inserted: 0, updated: 0, skipped: 0 };
    var collected = [];

    state.busy = true;
    state.done = null;
    state.errors = [];
    state.errorTotal = 0;
    paint();
    updateProgress(0, total, acc);

    function step() {
      if (idx >= total) { commit(); return; }

      var chunk = records.slice(idx, idx + IMPORT_LIMIT.batch);
      api('/api/import/preview', {
        method: 'POST',
        body: { entity: state.entity, strategy: state.strategy, rows: chunk }
      }).then(function (d) {
        acc.total += d.total;
        acc.duplicate += d.duplicate;
        acc.inserted += d.inserted;
        acc.updated += d.updated;
        acc.skipped += d.skipped;
        if (d.errors && d.errors.length) { collected = collected.concat(d.errors); }
        idx += chunk.length;
        updateProgress(idx, total, acc);
        step();
      }).catch(function (err) {
        state.busy = false;
        state.errors = err.errors || [];
        state.errorTotal = (err.errors || []).length;
        if (!state.errors.length) { showError(err); }
        paint();
      });
    }

    function commit() {
      if (collected.length) {
        state.busy = false;
        state.errors = collected.slice(0, 50);
        state.errorTotal = collected.length;
        paint();
        return;
      }
      api('/api/import/commit', {
        method: 'POST',
        body: { entity: state.entity, strategy: state.strategy, rows: records }
      }).then(function (d) {
        state.busy = false;
        state.done = d;
        state.errors = [];
        state.errorTotal = 0;
        paint();
        toast('导入完成：新增 ' + d.inserted + '，更新 ' + d.updated + '，跳过 ' + d.skipped, 'ok');
      }).catch(function (err) {
        state.busy = false;
        state.errors = err.errors || [];
        state.errorTotal = (err.errors || []).length;
        showError(err);
        paint();
      });
    }

    step();
  }

  paintDrop();
  if (state.rows) { paint(); }
}

/* ==========================================================================
   启动
   ========================================================================== */

/* 口令显示开关：中文输入法容易打出全角字符，肉眼看不出区别 */
document.getElementById('toggle-pwd').addEventListener('click', function (e) {
  e.preventDefault();
  var input = document.getElementById('login-password');
  var btn = e.currentTarget;
  var hidden = input.type === 'password';
  input.type = hidden ? 'text' : 'password';
  btn.textContent = hidden ? '隐藏' : '显示';
  input.focus();
});

/* 用户一开始输入就清掉上一次的登录错误，避免提示滞留 */
['login-username', 'login-password'].forEach(function (id) {
  var node = document.getElementById(id);
  node.addEventListener('input', function () {
    document.getElementById('login-error').textContent = '';
  });
});

Array.prototype.forEach.call(document.querySelectorAll('.role-btn'), function (btn) {
  btn.addEventListener('click', function () {
    var userInput = document.getElementById('login-username');
    var passInput = document.getElementById('login-password');
    userInput.value = btn.getAttribute('data-fill-user') || '';
    userInput.dispatchEvent(new Event('input', { bubbles: true }));
    passInput.value = '';
    passInput.focus();
  });
});

document.getElementById('login-form').addEventListener('submit', function (e) {
  e.preventDefault();

  var userInput = document.getElementById('login-username');
  var passInput = document.getElementById('login-password');
  var errBox = document.getElementById('login-error');
  var btn = document.getElementById('login-submit');
  var u = userInput.value.trim();
  var p = passInput.value;

  errBox.textContent = '';
  if (!u) { errBox.textContent = '请输入用户名'; userInput.focus(); return; }
  if (!p) { errBox.textContent = '请输入口令'; passInput.focus(); return; }

  btn.disabled = true;
  btn.textContent = '登录中…';

  api('/api/login', { method: 'POST', body: { username: u, password: p } })
    .then(function (d) {
      state.token = d.token;
      state.user = d.user;
      saveSession();
      btn.disabled = false;
      btn.textContent = '登录';
      passInput.value = '';
      showApp();
    })
    .catch(function (err) {
      btn.disabled = false;
      btn.textContent = '登录';
      errBox.textContent = err.message;
      passInput.value = '';
      passInput.focus();
    });
});

document.getElementById('logout-btn').addEventListener('click', function () {
  var token = state.token;
  state.token = token;                    /* 保持 token 以发出注销请求 */
  api('/api/logout', { method: 'POST' }).catch(function () { /* 注销失败也要清本地会话 */ })
    .then(function () {
      clearSession();
      showLogin();
      toast('已退出登录', 'ok');
    });
});

document.getElementById('sidebar-toggle').addEventListener('click', function () {
  document.getElementById('sidebar').classList.toggle('expanded');
});

/* 页面刷新后保持登录状态（U-10） */
if (loadSession()) {
  showApp();
} else {
  showLogin();
}
