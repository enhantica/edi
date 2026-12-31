// SPDX-License-Identifier: BSD-3-Clause
// Run against the built site: node tests/system/manual/check_public_docs.mjs website/_build
import assert from 'node:assert/strict';
import {execFile} from 'node:child_process';
import {readFile, readdir} from 'node:fs/promises';
import {extname, resolve, sep} from 'node:path';
import {after, before, test} from 'node:test';
import {fileURLToPath} from 'node:url';
import {promisify} from 'node:util';
import {openBrowser} from '../../fixtures/survey/events.mjs';

const root = fileURLToPath(new URL('../../../', import.meta.url));
const site = resolve(process.argv[2] ?? resolve(root, 'website/_build'));
const origin = 'http://docs.test';
const interfaces = {
  app: {folder: 'application', label: 'App'},
  python: {folder: 'python', label: 'Python'},
  cli: {folder: 'cli', label: 'Command line'},
};
const {stdout} = await promisify(execFile)(process.env.PYTHON || 'python', ['-c', `
import json
from pathlib import Path
import yaml

root = Path("docs/user/lessons")
sections = yaml.safe_load((root / "sections.yml").read_text())["sections"]
topics = {section["id"]: section["title"] for section in sections}
lessons = []
for path in sorted((root / "records").glob("*.yml")):
    row = yaml.safe_load(path.read_text())
    lesson = {key: row[key] for key in ("id", "title", "level", "interfaces")}
    lesson["topic"] = topics[row["section"]]
    lessons.append(lesson)
print(json.dumps(lessons))
`], {cwd: root, encoding: 'utf8'});
const records = JSON.parse(stdout);
assert(records.length > 0, 'Lesson coverage requires the checked-in records');

const readJson = async path => JSON.parse(await readFile(resolve(root, path), 'utf8'));
// live_examples: This manual release check verifies the shipped vocabulary.
const registry = await readJson('app/examples/tags.json');
const icons = await readJson('website/icons.json');
const media = {'.html': 'text/html', '.css': 'text/css', '.js': 'text/javascript'};
const sort = values => [...values].sort();
const clean = value => value.replace(/\s+/g, ' ').trim();
const chipSelector = ':is(.ed-tag, [data-ed-tag])';

let browser;
before(async () => { browser = await openBrowser(); });
after(async () => { await browser?.close(); });

async function withPage(run, options) {
  const page = await browser.newPage(options);
  page.setDefaultTimeout(2000);
  try {
    await page.route('**/*', async route => {
      const url = new URL(route.request().url());
      if (url.origin !== origin) return route.abort();
      const path = decodeURIComponent(url.pathname);
      const file = resolve(site, `.${path}`, ...(path.endsWith('/') ? ['index.html'] : []));
      assert(file.startsWith(site + sep), 'Every loaded asset must belong to the supplied site');
      return route.fulfill({path: file, contentType: media[extname(file)]}).catch(() => {
        return route.fulfill({status: 404});
      });
    });
    await run(page);
  } finally {
    await page.context().close();
  }
}

async function go(page, path) {
  const response = await page.goto(origin + path);
  assert(response?.ok(), `The built docs must serve ${path}`);
}

async function lessonTable(page) {
  const table = page.locator('article table').filter({
    has: page.locator('thead th').filter({hasText: /^\s*Lesson\s*$/}),
  });
  assert.equal(await table.count(), 1, 'Tutorials must have one lesson table');
  assert.deepEqual((await table.locator('thead th').allTextContents()).map(clean),
    ['Lesson', 'Level', 'Open in', 'Topic'], 'Lesson columns must identify the four record fields');
  return table;
}

const lessonPath = (folder, id) => `/${folder}/tutorials/lessons/${id}/`;
const rowId = value => value.match(/^\s*(\d+\.\d+)\b/)?.[1];

async function checkRows(table, expected, folder) {
  const rows = await table.locator('tbody tr:visible').evaluateAll((elements, selector) => elements.map(row =>
    Array.from(row.cells, cell => ({
      text: cell.innerText.trim(),
      chips: cell.querySelectorAll(selector).length,
      links: Array.from(cell.querySelectorAll('a[href]'), link => ({
        text: (link.getAttribute('aria-label') || link.innerText).trim(),
        path: new URL(link.href).pathname,
        chip: link.matches(selector) || Boolean(link.querySelector(selector)),
      })),
    })),
  ), chipSelector);
  assert.deepEqual(sort(rows.map(row => rowId(row[0].text))), sort(expected.map(row => row.id)),
    'Each eligible lesson must appear exactly once and be visible without JavaScript');
  const byId = new Map(expected.map(row => [row.id, row]));
  for (const [lesson, level, open, topic] of rows) {
    const record = byId.get(rowId(lesson.text));
    assert.equal(clean(lesson.text.replace(/^\s*\d+\.\d+[.\s–—:-]+/, '')), record.title,
      `Lesson ${record.id} must use its recorded title`);
    const supported = record.interfaces.map(key => interfaces[key]);
    const destinations = supported.map(({folder: name}) => lessonPath(name, record.id));
    assert(lesson.links.some(link => (folder ? [lessonPath(folder, record.id)] : destinations)
      .includes(link.path)), `Lesson ${record.id} must link to its lesson page`);
    assert.equal(level.text, record.level, `Lesson ${record.id} must display its recorded level`);
    assert.equal(topic.text, record.topic, `Lesson ${record.id} must display its section title`);
    assert(level.chips === 1 && topic.chips === 1 && open.links.every(link => link.chip),
      `Lesson ${record.id} must use chips for level, topic and interface links`);
    assert.deepEqual(sort(open.links.map(link => `${link.text}|${link.path}`)),
      sort(supported.map(({label, folder: name}) => `${label}|${lessonPath(name, record.id)}`)),
      `Lesson ${record.id} must link the available interfaces`);
  }
}

for (const [key, {folder}] of Object.entries({all: {folder: 'user-guide'}, ...interfaces})) {
  test(`${folder} lesson records are visible without JavaScript`, () => withPage(async page => {
    await go(page, `/${folder}/tutorials/`);
    const table = await lessonTable(page);
    const expected = key === 'all' ? records : records.filter(row => row.interfaces.includes(key));
    await checkRows(table, expected, key === 'all' ? null : folder);
  }, {javaScriptEnabled: false}));
}

async function checkVisible(table, expected, reason) {
  const cells = await table.locator('tbody tr:visible td:first-child').allTextContents();
  assert.deepEqual(sort(cells.map(rowId)), sort(expected.map(row => row.id)), reason);
}

async function choose(select, label) {
  const options = await select.locator('option').evaluateAll(nodes =>
    nodes.map(node => ({value: node.value, label: node.textContent.trim()})),
  );
  const option = options.find(item => item.label.replace(/\s*\(\d+\)$/, '') === label);
  assert(option, `The filter must offer the recorded label ${label}`);
  await select.selectOption(option.value);
}

test('the Tutorials controls filter the rendered rows', () => withPage(async page => {
  await go(page, '/user-guide/tutorials/');
  const table = await lessonTable(page);
  await checkVisible(table, records, 'Before filtering, all records must be visible');
  const article = page.locator('article');
  const facets = [
    ['level', row => [row.level], value => value],
    ['interface', row => row.interfaces, value => interfaces[value].label],
    ['topic', row => [row.topic], value => value],
  ];
  for (const [name, value, label] of facets) {
    const select = article.getByRole('combobox', {name: new RegExp(name, 'i')});
    for (const choice of new Set(records.flatMap(value))) {
      await choose(select, label(choice));
      await checkVisible(table, records.filter(row => value(row).includes(choice)),
        `Only lessons matching ${name} “${label(choice)}” should remain visible`);
    }
    await select.selectOption({index: 0});
    await checkVisible(table, records, `Clearing the ${name} filter must restore every lesson`);
  }
  const search = article.locator('input:is([type="search"],[aria-label*="search" i],[placeholder*="search" i])');
  assert.equal(await search.count(), 1, 'Tutorials must offer a text search in the article');
  const query = records.flatMap(row => row.title.match(/[a-z]{5,}/gi) ?? [])
    .map(word => word.toLowerCase())
    .find(word => records.some(row => !row.title.toLowerCase().includes(word)));
  assert(query, 'The title search needs a query that matches only some records');
  await search.fill(query);
  await checkVisible(table, records.filter(row => row.title.toLowerCase().includes(query)),
    'Text search must show exactly the matching lesson titles');
  await search.fill('no-matching-lesson-9742');
  await checkVisible(table, [], 'An unmatched search must show zero lessons');
  await search.fill('');
  await checkVisible(table, records, 'Clearing search must restore every lesson');
}));

async function chipPages() {
  const files = await readdir(site, {recursive: true});
  const pages = [];
  for (const file of files.filter(path => path.endsWith('.html'))) {
    const html = await readFile(resolve(site, file), 'utf8');
    if (/class=["'][^"']*\bed-tag\b|\bdata-ed-tag=/i.test(html)) {
      pages.push('/' + file.replace(/index\.html$/, ''));
    }
  }
  return pages;
}

const rgb = hex => hex.match(/[a-f\d]{2}/gi).map(value => parseInt(value, 16));
const nearRgb = (actual, expected) => actual?.length === 3 &&
  actual.every((channel, index) => Math.abs(channel - expected[index]) <= 1);

function checkChip(chip, theme, path) {
  const context = `${path}: ${chip.label} (${chip.classes}) in ${theme}`;
  const item = registry.tags[chip.family]?.[chip.token];
  assert(item && item.label === chip.label, `Chip must resolve to its app registry entry: ${context}`);
  const ink = rgb(registry.tones[item.tone][theme]);
  const base = rgb(theme === 'light' ? '#ffffff' : '#262626');
  const background = item.default ? base.map((value, i) => value * .87 + ink[i] * .13) : base;
  assert(nearRgb(chip.color, ink), `Chip ink must use the app tone: ${context}`);
  assert((chip.fill[3] ?? 1) === 1 && nearRgb(chip.fill.slice(0, 3), background), `Chip fill must use the app tint or plain base: ${context}`);
  assert(chip.borderWidth === '1px' && chip.borderStyle !== 'none',
    `Chip must draw the app's one-pixel border: ${context}`);
  assert(chip.border && nearRgb(chip.border.slice(0, 3), ink) &&
    Math.abs((chip.border[3] ?? 1) - .35) <= .01,
    `Chip border must use the app's tone at 35% opacity: ${context}`);
  const icon = item.icon?.startsWith('ed:')
    ? String.fromCodePoint(icons[item.icon.slice(3)].codepoint) : item.glyph || '';
  assert.equal(chip.icon, icon, `Chip icon must match its registry glyph: ${context}`);
}

for (const [theme, scheme] of [['light', 'default'], ['dark', 'slate']]) {
  test(`all docs chips follow app tag styles in the ${theme} theme`, () => withPage(async page => {
    const pages = await chipPages();
    assert(pages.includes('/user-guide/features/') && pages.includes('/user-guide/glossary/'),
      'Chip coverage must include Features and Glossary');
    for (const path of pages) {
      await go(page, path);
      await page.evaluate(value => document.body.setAttribute('data-md-color-scheme', value), scheme);
      const chips = await page.locator(chipSelector).evaluateAll(nodes => nodes.map(node => {
        const label = node.cloneNode(true);
        const iconSelector = '.ed-reference-icon, svg, [aria-hidden="true"]';
        label.querySelectorAll(iconSelector).forEach(icon => icon.remove());
        const style = getComputedStyle(node);
        const color = value => {
          const values = value.match(/[\d.]+/g)?.map(Number);
          if (!values) return [];
          if (value.startsWith('color(srgb ')) {
            return [...values.slice(0, 3).map(channel => channel * 255), ...values.slice(3)];
          }
          return values;
        };
        return {
          family: node.dataset.edTag, token: node.dataset.edToken, classes: node.className,
          label: label.textContent.trim(), color: color(style.color),
          icon: node.querySelector(iconSelector)?.textContent.trim() || '',
          fill: color(style.backgroundColor),
          borderWidth: style.borderTopWidth, borderStyle: style.borderTopStyle,
          border: color(style.borderTopColor),
        };
      }));
      for (const chip of chips) checkChip(chip, theme, path);
    }
  }));
}

async function features(page) {
  await go(page, '/user-guide/features/');
  return page.locator('article').evaluate(article => {
    const legend = new Map([...article.querySelectorAll('li')].flatMap(item => {
      const status = item.textContent.trim().match(/^(Available|Partial|Planned|Proposed)\b/i);
      const draw = item.querySelector('svg');
      return status && draw ? [[draw.innerHTML, status[1].toLowerCase()]] : [];
    }));
    const sections = [];
    let heading;
    for (const item of article.querySelectorAll('h2, h3, table')) {
      if (item.matches('h2, h3')) {
        heading = item.textContent.replace(/[¶\uE000-\uF8FF]/g, '').trim();
        continue;
      }
      const rows = [...item.querySelectorAll('tbody tr')].flatMap(row => {
        const [cell, ...availability] = [...row.cells];
        if (!cell || !availability.length) return [];
        const copy = cell.cloneNode(true);
        copy.querySelectorAll('.ed-tag, svg').forEach(child => child.remove());
        return [{
          name: copy.textContent.trim().replace(/\s+/g, ' '),
          tags: [...cell.querySelectorAll('.ed-tag')].map(tag => tag.textContent.trim()),
          status: availability.map(entry => legend.get(entry.querySelector('svg')?.innerHTML)),
        }];
      });
      sections.push({heading, rows});
    }
    return sections;
  });
}

function named(rows, name) {
  const found = rows.filter(row => row.name === name);
  assert.equal(found.length, 1, `Features must list exactly one “${name}” row`);
  return found[0];
}

function sectionRows(sections, heading) {
  const section = sections.filter(item => item.heading === heading);
  assert.equal(section.length, 1, `Features must have a table under “${heading}”`);
  return section[0].rows;
}

test('the 2D powder row uses the requested wording', () => withPage(async page => {
  const sections = await features(page);
  const rows = sectionRows(sections, 'Diffraction modes');
  const row = named(rows, '2D powder data fitted without reducing it to one pattern');
  assert.deepEqual(row.status, ['proposed', 'proposed', 'proposed'], '2D powder fitting is proposed');
  assert(!sections.flatMap(item => item.rows).some(item => item.name === '2D Rietveld fitting'),
    'Features must retire the previous 2D row wording');
}));

test('Features keeps All types rows when filtering for a specific experiment', () => withPage(async page => {
  await go(page, '/user-guide/features/');
  const article = page.locator('article');
  const rowWith = name => article.locator('tbody tr').filter({
    has: page.getByRole('link', {name, exact: true}),
  });
  const everyType = rowWith('As separate experiments');
  const powderOnly = rowWith('As a scan');
  assert.equal(await everyType.locator(chipSelector).innerText(), 'All types',
    'Features must mark the row for every experiment with the All types chip');
  assert(await powderOnly.isVisible(), 'The powder-only control must start visible');
  await choose(article.getByRole('combobox', {name: 'Sample form'}), 'Single-crystal diffraction');
  await choose(article.getByRole('combobox', {name: 'Probe'}), 'X-ray diffraction');
  await choose(article.getByRole('combobox', {name: 'Beam mode'}), 'Time of flight');
  assert(await powderOnly.isHidden(), 'Single-crystal filtering must hide the powder-only control');
  assert(await everyType.isVisible(), 'Choosing an experiment type must keep rows that support all types');
}));

test('X-ray single crystal is partial and tagged sc and xray', () => withPage(async page => {
  const row = named(sectionRows(await features(page), 'Diffraction modes'), 'X-ray single crystal');
  assert.deepEqual(sort(row.tags), ['sc', 'xray'], 'X-ray single crystal needs both experiment tags');
  assert.deepEqual(row.status, ['partial', 'partial', 'partial'],
    'X-ray single crystal must be partial in each interface column');
}));

test('the shared-atoms joint fit is planned under Several datasets', () => withPage(async page => {
  const sections = await features(page);
  const row = named(sectionRows(sections, 'Several datasets'),
    'Joint fit with shared atoms and a separate cell per experiment');
  assert.deepEqual(row.status, ['planned', 'planned', 'planned'], 'The joint fit is planned');
  assert(!sections.flatMap(item => item.rows)
    .some(item => item.name === 'One structure in experiments with their own cells'),
  'Features must retire the previous shared-atoms row wording');
}));

test('proposed rows are last in Diffraction modes', () => withPage(async page => {
  const rows = sectionRows(await features(page), 'Diffraction modes');
  const proposed = rows.map(row => row.status.includes('proposed'));
  assert(proposed.includes(true) && proposed.includes(false),
    'Diffraction modes must contain proposed and currently supported work');
  assert.deepEqual(proposed, [...proposed].sort((a, b) => Number(a) - Number(b)),
    'Every proposed diffraction mode must follow all other modes');
}));
