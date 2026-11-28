import assert from 'node:assert/strict';
import { readFile, readdir, access } from 'node:fs/promises';
import { join, resolve, relative } from 'node:path';
import { pathToFileURL, fileURLToPath } from 'node:url';
import vm from 'node:vm';
import { workspace, cachedToolchain } from './toolchain.mjs';

const output = resolve(workspace, '../Documentation');
const read = file => readFile(file, 'utf8');
const manifest = JSON.parse(await read(join(output, 'DocData/manifest.json')));
const config = JSON.parse(await read(join(workspace, 'cydoc.config.json')));
const report = JSON.parse(await read(join(output, 'DocData/translation-report.json')));
const { createDocumentation, hasAnchor } = await import(pathToFileURL(join(cachedToolchain, 'dist/index.js')));
const { Window } = await import(pathToFileURL(join(cachedToolchain, 'node_modules/happy-dom/lib/index.js')));
const docs = createDocumentation(manifest);
let checks = 0;
const check = (condition, message) => { ++checks; assert.ok(condition, message); };
const path = ['overview', 'integration', 'quickstart', 'authorization', 'sync', 'tutorial',
  'attachments', 'rtc', 'bridge', 'lifecycle', 'troubleshooting', 'limits', 'api', 'licensing'];

assert.deepEqual(docs.availableLocales().map(locale => locale.code), ['en', 'fr']);
assert.deepEqual(config.modules, ['graph']);
for (const key of ['missing', 'outdated', 'untracked']) assert.deepEqual(report[key], []);
for (const locale of ['en', 'fr']) {
  const pages = docs.pages(locale);
  assert.equal(pages.length, path.length);
  for (let index = 0; index < path.length; ++index) {
    const page = docs.resolve(path[index], locale).page;
    check(page.locale === locale && page.text.trim(), `Missing translation: ${locale}/${page.id}`);
    assert.equal(page.previous, index ? path[index - 1] : '');
    assert.equal(page.next, path[index + 1] || '');
    const ids = page.headings.map(heading => heading.id);
    check(new Set(ids).size === ids.length, `Duplicate section: ${locale}/${page.id}`);
    check(!/DocAI\.md|coding assistants|verification history/i.test(page.title), 'Internal content in navigation');
  }
}
for (const page of docs.pages('en')) {
  const translation = docs.resolve(page.id, 'fr').page;
  assert.deepEqual(translation.headings.map(item => item.id), page.headings.map(item => item.id));
  assert.equal(translation.parent, page.parent);
  assert.equal(translation.sourceRevision, page.revision);
}
{
  const baseline = JSON.parse(await read(join(workspace, 'compatibility.json')));
  for (const page of baseline.pages) {
    const updated = docs.resolve(page.id, page.locale)?.page;
    check(updated?.locale === page.locale, `Removed original page: ${page.locale}/${page.id}`);
    for (const anchor of [...page.headings, ...page.anchors])
      check(hasAnchor(updated, anchor), `Removed original anchor: ${page.id}#${anchor}`);
  }
}

const html = await read(join(output, 'Documentation.html'));
check(!/type=["']module["']|https?:\/\//i.test(html), 'Offline entry must use local classic resources');
for (const match of html.matchAll(/(?:src|href)="([^"]+)"/g)) {
  const target = match[1];
  if (target.startsWith('#')) continue;
  check(!target.includes('..') && target.startsWith('DocData/'), `Nonlocal reader resource: ${target}`);
  await access(join(output, target));
}
const scripts = new Map();
for (const name of await readdir(join(output, 'DocData')))
  if (name.endsWith('.js')) scripts.set(name, await read(join(output, 'DocData', name)));
const scope = vm.createContext({});
vm.runInContext(scripts.get('data.js'), scope);
assert.deepEqual(JSON.parse(JSON.stringify(scope.CYDOC_DATA)), manifest);
assert.deepEqual(Array.from(scope.CYDOC_OPTIONS.modules), ['graph']);
check(scripts.has('media-graph.js') && !scripts.has('media-mesh.js'), 'Optional reader selection');
for (const locale of ['en', 'fr']) {
  const results = docs.search('Download paused', locale, 30);
  check(results.some(result => result.page.id === 'attachments'), `Attachment search: ${locale}`);
  check(results.some(result => result.anchor && hasAnchor(result.page, result.anchor)), `Section search: ${locale}`);
}
for (const filename of ['README.md', 'README.fr.md', 'VERSION.md', 'VERSION.fr.md']) {
  const source = await read(join(workspace, '..', filename));
  for (const match of source.matchAll(/\]\(([^)]+)\)|href="([^"]+)"/g)) {
    const href = match[1] || match[2];
    if (/^[a-z]+:|^#/i.test(href)) continue;
    await access(resolve(workspace, '..', decodeURIComponent(href.split('#')[0])));
    if (href.includes('Documentation.html#/')) {
      const [locale, page, anchor] = href.split('#/')[1].split('/');
      const target = docs.resolve(page, locale)?.page;
      check(target?.locale === locale && (!anchor || hasAnchor(target, anchor)), `Broken README help route: ${href}`);
    }
  }
}

// Execute the actual exported classic scripts in a file-origin DOM fixture. Resource loading is
// disabled; the lazy loader can read only preloaded scripts from this export. No desktop or server.
const window = new Window({ url: pathToFileURL(join(output, 'Documentation.html')).href + '#/en/overview',
  settings: { disableJavaScriptFileLoading: true, enableJavaScriptEvaluation: false,
    enableImageFileLoading: false, enableCSSFileLoading: false } });
let networkCalls = 0;
const runtimeErrors = [];
const denyNetwork = () => { ++networkCalls; throw new Error('Unexpected network request in offline reader'); };
window.fetch = denyNetwork;
window.XMLHttpRequest = class { constructor() { denyNetwork(); } };
window.WebSocket = class { constructor() { denyNetwork(); } };
window.addEventListener('error', event => runtimeErrors.push(event.message));
window.scrollTo = () => {};
window.IntersectionObserver = class {
  constructor(callback) { this.callback = callback; }
  observe(target) { this.callback([{ isIntersecting: true, target }], this); }
  unobserve() {}
  disconnect() {}
};
const append = window.document.head.append.bind(window.document.head);
const scriptContext = vm.createContext(window);
const classicScript = source => {
  new vm.Script(source).runInContext(scriptContext);
};
window.document.head.append = (...nodes) => {
  for (const node of nodes) {
    if (node.tagName === 'SCRIPT' && node.src) {
      const file = fileURLToPath(node.src);
      const name = relative(join(output, 'DocData'), file).replaceAll('\\', '/');
      check(!name.includes('/') && scripts.has(name), `Unexpected lazy resource: ${node.src}`);
      queueMicrotask(() => {
        try { classicScript(scripts.get(name)); node.dispatchEvent(new window.Event('load')); }
        catch (error) { runtimeErrors.push(error.message); node.dispatchEvent(new window.Event('error')); }
      });
    } else append(node);
  }
};
const settle = () => new Promise(resolve => setTimeout(resolve, 20));
const go = async (locale, page, anchor = '') => {
  window.location.hash = `#/${locale}/${page}${anchor ? '/' + anchor : ''}`;
  window.dispatchEvent(new window.Event('hashchange'));
  await settle();
  check(window.document.documentElement.lang === locale, `Reader language: ${locale}`);
  check(window.document.querySelector('main h1')?.textContent === docs.resolve(page, locale).page.title,
    `Reader navigation: ${locale}/${page}`);
};
try {
  window.document.body.innerHTML = '<div id="app"></div>';
  classicScript(scripts.get('data.js'));
  classicScript(scripts.get('viewer.js'));
  await settle();
  for (const locale of ['en', 'fr']) {
    for (const page of path) await go(locale, page);
    await go(locale, 'overview');
    check(!window.document.querySelector('.pagination-previous'), 'Explicit start of reading path');
    check(window.document.querySelector('.pagination-next')?.getAttribute('href') === `#/${locale}/integration`, 'Next learning step');
    await go(locale, 'licensing');
    check(!window.document.querySelector('.pagination-next'), 'Explicit end of reading path');
    await go(locale, 'quickstart');
    check(window.document.querySelectorAll('.step-result').length === 3, 'Expected step results');
    check(window.document.querySelectorAll('.step-troubleshooting').length === 3, 'Step troubleshooting');
    check(window.document.querySelector('.step-result').textContent.includes(locale === 'fr' ? 'Résultat attendu' : 'Expected result'), 'Translated step labels');
    await go(locale, 'authorization', 'decision-flow');
    const expand = window.document.querySelector('.diagram-expand');
    check(expand, 'Diagram enlargement control');
    expand.click();
    check(window.document.querySelector('.diagram-dialog')?.open, 'In-window diagram enlargement');
    window.document.querySelector('.diagram-dialog').dispatchEvent(new window.Event('cancel', { cancelable: true }));
    check(!window.document.querySelector('.diagram-dialog')?.open, 'Diagram dismissal');
    await go(locale, 'integration', 'module-map');
    const graph = window.document.querySelector('[data-cydoc-id="module-dependencies-graph"]');
    check(graph?.querySelectorAll('[data-node]').length === 6,
      `Packaged graph mounted: ${JSON.stringify({ errors: runtimeErrors, html: graph?.outerHTML.slice(0, 800) })}`);
    const explore = graph.querySelector('[data-graph="explore"]');
    check(explore?.getAttribute('aria-pressed') === 'false', 'Graph starts in reading mode');
    explore.click();
    check(explore.getAttribute('aria-pressed') === 'true', 'Graph exploration');
    graph.querySelector('.media-stage').dispatchEvent(new window.KeyboardEvent('keydown', { key: 'Escape', bubbles: true, cancelable: true }));
    check(explore.getAttribute('aria-pressed') === 'false', 'Escape exits graph exploration');
    const text = graph.querySelector('.graph-text-view');
    text.open = true; text.dispatchEvent(new window.Event('toggle'));
    check(text.querySelectorAll('.graph-node-list > li').length === 6, 'Accessible graph text view');
    const filter = text.querySelector('input');
    filter.value = 'Attachments'; filter.dispatchEvent(new window.Event('input', { bubbles: true }));
    check(text.querySelectorAll('.graph-node-list > li').length === 1, 'Graph text filtering');
    check(text.querySelector('a')?.getAttribute('href') === `#/${locale}/attachments`, 'Graph documentation route');
  }
  assert.deepEqual(runtimeErrors, []);
  check(networkCalls === 0, 'Offline bootstrap and lazy graph make no network requests');
} finally { await window.happyDOM.abort(); window.close(); }

console.log(`Verified ${manifest.pages.length} localized pages, ${checks} content/DOM checks, existing anchors and file-origin offline bootstrap.`);
