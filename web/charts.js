/* 移植自知衡的柱状图与横向对比图。只缩放绘图坐标，分段、名次和加权分均取自接口。 */
(function () {
  'use strict';

  function svgNode(tag, attrs, text) {
    var node = document.createElementNS('http://www.w3.org/2000/svg', tag);
    Object.keys(attrs).forEach(function (key) { node.setAttribute(key, attrs[key]); });
    if (text !== undefined) { node.textContent = text; }
    return node;
  }

  function chart(height, label) {
    var box = document.createElement('div');
    box.className = 'score-chart';
    box.appendChild(svgNode('svg', { viewBox: '0 0 400 ' + height, role: 'img', 'aria-label': label }));
    return box;
  }

  function emptyChart(message) {
    var p = document.createElement('p');
    p.className = 'muted';
    p.textContent = message;
    return p;
  }

  function verticalBarChart(values, labels) {
    if (!Array.isArray(values) || !Array.isArray(labels) || values.length !== labels.length ||
        !values.length || !values.every(function (n) { return Number.isSafeInteger(n) && n >= 0; })) {
      return emptyChart('暂无分布数据');
    }
    var max = Math.max.apply(null, values);
    if (!max) { return emptyChart('暂无有效成绩'); }
    var tips = labels.map(function (label, i) { return label + ' 分：' + values[i] + ' 人'; });
    var box = chart(210, '各分数段人数，' + tips.join('，'));
    var svg = box.firstChild;
    var step = Math.ceil(max / 4);
    var ticks = Math.ceil(max / step);
    var band = 352 / labels.length;
    var barWidth = Math.min(48, band * 0.56);
    for (var i = 0; i <= ticks; i++) {
      var y = 176 - 150 * i / ticks;
      svg.appendChild(svgNode('line', { x1: 40, x2: 392, y1: y, y2: y }));
      svg.appendChild(svgNode('text', { x: 35, y: y + 5, 'text-anchor': 'end' }, i * step));
    }
    values.forEach(function (value, index) {
      var x = 40 + band * (index + 0.5);
      var h = 150 * value / (step * ticks);
      var group = svgNode('g', { 'text-anchor': 'middle' });
      group.appendChild(svgNode('title', {}, tips[index]));
      group.appendChild(svgNode('rect', { x: x - barWidth / 2, y: 176 - h, width: barWidth,
        height: h, rx: 4, class: 'chart-bar-fill' }));
      group.appendChild(svgNode('text', { x: x, y: 168 - h, class: 'chart-value' }, value));
      group.appendChild(svgNode('text', { x: x, y: 198 }, labels[index]));
      svg.appendChild(group);
    });
    return box;
  }

  function horizontalBars(items) {
    if (!items.length) { return emptyChart('暂无排名数据'); }
    if (!items.every(function (r) {
      return Number.isFinite(r.weighted_average) && r.weighted_average >= 0 && r.weighted_average <= 100 &&
        Number.isInteger(r.rank) && typeof r.name === 'string';
    })) { return emptyChart('排名图数据不完整，请查看下表'); }
    var rowHeight = 30;
    var box = chart(items.length * rowHeight + 8, '班级排名与加权平均分，完整数据见下表');
    items.forEach(function (r, index) {
      var y = 14 + index * rowHeight;
      var label = r.rank + '  ' + r.name;
      var chars = Array.from(label);
      var shortLabel = chars.length > 8 ? chars.slice(0, 7).join('') + '…' : label;
      var score = r.weighted_average.toFixed(2);
      var group = svgNode('g', {});
      group.appendChild(svgNode('title', {}, label + '：' + score + ' 分'));
      group.appendChild(svgNode('text', { x: 0, y: y + 10 }, shortLabel));
      group.appendChild(svgNode('rect', { x: 116, y: y, width: 222, height: 10, rx: 5, class: 'chart-track' }));
      group.appendChild(svgNode('rect', { x: 116, y: y, width: 222 * r.weighted_average / 100,
        height: 10, rx: 5, class: 'chart-bar-fill' }));
      group.appendChild(svgNode('text', { x: 398, y: y + 10, 'text-anchor': 'end', class: 'chart-value' }, score));
      box.firstChild.appendChild(group);
    });
    return box;
  }

  window.ZHCharts = { bar: verticalBarChart, horizontalBars: horizontalBars };
}());
