/* Free-identifier check for the JavaScript files of the main page (index.js and the files it loads:
 * firewall.js, group.js, network.js, vpn.js, system.js, maint.js).
 *
 * Splitting one big script into several files breaks in one typical way: a name stays behind in
 * the other file. In strict mode that is a ReferenceError only when the code runs, so a test that
 * does not reach the line does not see it. This tool parses each file, resolves every identifier
 * against the scopes of the file itself and reports the ones that are declared nowhere in it
 * and are not browser or JavaScript globals.
 *
 * It needs the acorn parser that is bundled with Node:
 *   node --expose-internals tools/js_scope_check.js [--core index.js] <file.js>...
 *   node --expose-internals tools/js_scope_check.js --self-test
 * (a plain "acorn" package found by require() is used when the internal one is not available).
 * With --core, a free name that index.js declares is reported with a hint: the module has to
 * take it from the services object (P) the core passes to init().
 * Exit status: 0 = clean, 1 = free identifiers (or a failed self-test), 2 = no parser. */
'use strict';
const fs = require('fs'), assert = require('assert');

function loadAcorn() {
  for (const name of ['internal/deps/acorn/acorn/dist/acorn', 'acorn']) {
    try { return require(name); } catch (e) { /* try the next one */ }
  }
  return null;
}

/* what a browser page may use without declaring it */
const GLOBALS = new Set(('window document location localStorage sessionStorage history navigator console self screen globalThis ' +
  'fetch Promise Date Math JSON Object Array String Number Boolean RegExp Error TypeError RangeError SyntaxError ReferenceError EvalError URIError ' +
  'Function Symbol Set Map WeakMap WeakSet Proxy Reflect Intl ' +
  'parseInt parseFloat isNaN isFinite NaN Infinity undefined encodeURIComponent decodeURIComponent encodeURI decodeURI escape unescape ' +
  'setTimeout clearTimeout setInterval clearInterval requestAnimationFrame cancelAnimationFrame ' +
  'Uint8Array Uint8ClampedArray Int8Array Uint16Array Int16Array Uint32Array Int32Array Float32Array Float64Array ArrayBuffer DataView ' +
  'TextEncoder TextDecoder URLSearchParams URL FormData Blob File FileReader Headers Request Response AbortController AbortSignal ' +
  'XMLHttpRequest Event CustomEvent atob btoa crypto performance alert confirm prompt getComputedStyle matchMedia').split(' '));

function analyze(acorn, src) {
  const ast = acorn.parse(src, {ecmaVersion: 'latest', sourceType: 'script', locations: true});
  const free = new Map(), declared = new Set();
  const newScope = parent => ({vars: new Set(), parent});
  const has = (s, n) => { for (; s; s = s.parent) if (s.vars.has(n)) return true; return false; };
  const declare = (s, n) => { s.vars.add(n); declared.add(n); };
  const isNode = v => v && typeof v.type === 'string';
  const children = (n, fn) => {
    for (const k of Object.keys(n)) {
      if (k === 'type' || k === 'loc' || k === 'start' || k === 'end') continue;
      const v = n[k];
      if (Array.isArray(v)) v.forEach(c => { if (isNode(c)) fn(c); }); else if (isNode(v)) fn(v);
    }
  };
  function declarePattern(s, p) {
    if (!p) return;
    if (p.type === 'Identifier') declare(s, p.name);
    else if (p.type === 'ObjectPattern') p.properties.forEach(q => declarePattern(s, q.type === 'RestElement' ? q.argument : q.value));
    else if (p.type === 'ArrayPattern') p.elements.forEach(e => declarePattern(s, e));
    else if (p.type === 'AssignmentPattern') declarePattern(s, p.left);
    else if (p.type === 'RestElement') declarePattern(s, p.argument);
  }
  /* var and function declarations belong to the enclosing function (let/const are treated the same: the page is ES5) */
  function hoist(n, s) {
    if (n.type === 'VariableDeclaration') n.declarations.forEach(d => declarePattern(s, d.id));
    if (n.type === 'FunctionDeclaration' || n.type === 'ClassDeclaration') { declare(s, n.id.name); return; }
    if (n.type === 'FunctionExpression' || n.type === 'ArrowFunctionExpression' || n.type === 'ClassExpression') return;
    children(n, c => hoist(c, s));
  }
  function ref(n, s) {
    if (has(s, n.name) || GLOBALS.has(n.name)) return;
    if (!free.has(n.name)) free.set(n.name, []);
    free.get(n.name).push(n.loc.start.line);
  }
  function fn(n, s) {
    const f = newScope(s);
    if (n.type === 'FunctionExpression' && n.id) declare(f, n.id.name);
    n.params.forEach(p => declarePattern(f, p));
    if (n.type !== 'ArrowFunctionExpression') f.vars.add('arguments');
    n.params.forEach(p => { if (p.type === 'AssignmentPattern') visit(p.right, f); });
    if (n.body.type === 'BlockStatement') hoist(n.body, f);
    visit(n.body, f);
  }
  function visit(n, s) {
    switch (n.type) {
      case 'Identifier': return ref(n, s);
      case 'MemberExpression': visit(n.object, s); if (n.computed) visit(n.property, s); return;
      case 'Property': if (n.computed) visit(n.key, s); return visit(n.value, s);
      case 'MethodDefinition': case 'PropertyDefinition': if (n.computed) visit(n.key, s); if (n.value) visit(n.value, s); return;
      case 'LabeledStatement': return visit(n.body, s);
      case 'BreakStatement': case 'ContinueStatement': case 'MetaProperty': return;
      case 'UnaryExpression': if (n.operator === 'typeof' && n.argument.type === 'Identifier') return; break;
      case 'VariableDeclarator': if (n.init) visit(n.init, s); return;
      case 'FunctionDeclaration': case 'FunctionExpression': case 'ArrowFunctionExpression': return fn(n, s);
      case 'ClassDeclaration': case 'ClassExpression': if (n.superClass) visit(n.superClass, s); return visit(n.body, s);
      case 'CatchClause': { const c = newScope(s); declarePattern(c, n.param); return visit(n.body, c); }
    }
    children(n, c => visit(c, s));
  }
  const top = newScope(null);
  hoist(ast, top);
  visit(ast, top);
  return {free, declared};
}

function selfTest(acorn) {
  const free = src => [...analyze(acorn, src).free.keys()].sort();
  assert.deepStrictEqual(free('(function () { var a = 1; return a + b; }());'), ['b'], 'an undeclared name is reported');
  assert.deepStrictEqual(free('(function () { "use strict"; function f(x) { return x + y; } var y = 2; return f(1); }());'), [], 'hoisted var, function and parameter');
  assert.deepStrictEqual(free('(function () { return g(1); function g(v) { return v; } }());'), [], 'a function declaration is visible before it');
  assert.deepStrictEqual(free('var o = {key: 1, other: o2}; o.prop = o.key; x.y;'), ['o2', 'x'], 'property names and member names are not references');
  assert.deepStrictEqual(free('try { a(); } catch (e) { e.m(); } a2: for (;;) { break a2; }'), ['a'], 'catch parameter and labels');
  assert.deepStrictEqual(free('var r = function self(n) { return n ? self(n - 1) : 0; };'), [], 'a named function expression sees its own name');
  assert.deepStrictEqual(free('if (typeof maybe !== "undefined") window.x = document.body;'), [], 'typeof of an unknown name, and browser globals');
  assert.deepStrictEqual(free('(function () { return arguments.length; }());'), [], 'arguments');
  assert.deepStrictEqual(free('(function () { for (var i in o) { z = i; } }());'), ['o', 'z'], 'an assignment to an undeclared name is a reference');
  /* a module the way index.js loads it: P gives the shared services, a name from the core that is not taken from P is free */
  const mod = '(function (glob) { (glob.lvwrMods = glob.lvwrMods || {}).t = {api: 1, init: function (P) { var $ = P.$, post = P.post;\n' +
    'function save() { return post($("x")).then(function () { return renderStatus(); }); }\nreturn {fill: save}; }}; }(typeof globalThis !== "undefined" ? globalThis : window));';
  assert.deepStrictEqual(free(mod), ['renderStatus'], 'a core function used without P is found');
  assert.deepStrictEqual(analyze(acorn, mod).free.get('renderStatus'), [2], 'with its line');
}

function main(argv) {
  const acorn = loadAcorn();
  if (!acorn) { console.error('js_scope_check: no acorn parser: run with node --expose-internals'); return 2; }
  if (argv.includes('--self-test')) { selfTest(acorn); console.log('PASS: js_scope_check self-test'); return 0; }
  let coreFile = null;
  const files = [];
  for (let i = 0; i < argv.length; i++) { if (argv[i] === '--core') coreFile = argv[++i]; else files.push(argv[i]); }
  assert(files.length, 'usage: js_scope_check.js [--core index.js] <file.js>...');
  const core = coreFile ? analyze(acorn, fs.readFileSync(coreFile, 'utf8')).declared : new Set();
  let bad = 0;
  for (const file of files) {
    const r = analyze(acorn, fs.readFileSync(file, 'utf8'));
    for (const [name, lines] of r.free) {
      bad++;
      const hint = core.has(name) && file !== coreFile ? ' (declared in ' + coreFile + ': take it from P)' : '';
      console.error(file + ':' + lines[0] + ': free identifier ' + name + (lines.length > 1 ? ' (' + lines.length + ' uses)' : '') + hint);
    }
  }
  if (bad) { console.error('FAIL: js_scope_check: ' + bad + ' free identifier(s)'); return 1; }
  console.log('PASS: js_scope_check: ' + files.length + ' files, no free identifiers');
  return 0;
}

process.exitCode = main(process.argv.slice(2));
