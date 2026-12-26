/* Layout and tab accessibility checks on the page sources (node tools/ui_layout_test.js <web dir>) */
const fs = require('fs'), path = require('path'), assert = require('assert');
const dir = process.argv[2];
const rd = n => fs.readFileSync(path.join(dir, n), 'utf8');
const css = rd('index.css'), js = rd('index.js'), html = rd('index.html');
/* sidebar: one screen-only media query from 1024 px, 148 px column, 14.5 px base font */
const m = css.match(/@media screen and \(min-width:1024px\)\{([\s\S]*?)\n\}\n/);
assert(m, 'desktop media query');
assert(/padding:0 0 48px 148px/.test(m[1]) && /grid-template-columns:minmax\(24px,1fr\) minmax\(0,1080px\)/.test(m[1]), 'content leaves 148 px for the sidebar');
assert(/main>\.side\{[^}]*position:fixed;left:0;top:0;bottom:0;width:148px;height:100vh/.test(m[1]), 'sidebar fixed, full window height, independent of the content');
assert(/\.side nav\.tabs\{[^}]*flex-direction:column/.test(m[1]), 'vertical tabs');
assert(/main>:not\(\.side\)\{grid-column:2\}/.test(m[1]), 'content beside the sidebar');
assert(/\.side\{display:contents\}/.test(css.slice(0, css.indexOf('@media screen and (min-width:1024px)'))), 'phone: .side transparent');
/* the header is inside the sidebar (aside.side contains header and nav, before the content) */
const side = html.match(/<aside class="side">([\s\S]*?)<\/aside>/);
assert(side && /<header>/.test(side[1]) && /<nav class="tabs"/.test(side[1]) && /hdr-pill/.test(side[1]), 'header in sidebar');
assert(!/<header>/.test(html.slice(html.indexOf('</aside>'))), 'no header outside the sidebar');
assert(/font-size:14\.5px/.test(m[1]), 'compact font');
assert(!/min-width:1024px[\s\S]*min-width:1024px/.test(css), 'single desktop block');
/* B71 minimal */
assert(/\.scroll>table\{min-width:\d+px\}/.test(css), 'wide table scrolls');
/* B70: ARIA wiring in the markup and keyboard handling in the code */
['status', 'network', 'vpn', 'group', 'maintenance', 'system'].forEach(t => {
  assert(html.indexOf('id="t-' + t + '" data-tab="' + t + '"') > 0, 'tab id ' + t);
});
assert((html.match(/role="tabpanel" aria-labelledby="t-/g) || []).length === 6, 'panels labelled');
assert(/setAttribute\('aria-selected'/.test(js) && /setAttribute\('tabindex'/.test(js) && /setAttribute\('aria-controls'/.test(js), 'roving tabindex and aria-controls');
['ArrowRight', 'ArrowLeft', 'ArrowDown', 'ArrowUp', 'Home', 'End'].forEach(k => assert(js.indexOf("'" + k + "'") > 0, k));
/* firmware line: in the header markup (phone), at the bottom of the sidebar on desktop */
assert(/\.side header,\.side \.hdr-text\{display:contents\}/.test(m[1]), 'header children are sidebar items');
assert(/\.side #subtitle\{order:9;/.test(m[1]), 'firmware details last in the sidebar');
assert(/\.side #subtitle \.sep\{display:none\}/.test(m[1]) && /\.side #subtitle \.built\{display:block\}/.test(m[1]), 'sidebar: build date on its own line, no separator');
assert(/textContent = ' · ';/.test(js) && /textContent = 'built ' \+ built;/.test(js) && !/#subtitle \.(sep|built)/.test(css.slice(0, css.indexOf('@media screen and (min-width:1024px)'))), 'phone: one line with the separator');
assert(/\.side \.logo\{[^}]*margin:\d+px auto 0/.test(m[1]) && /\.side header h1\{[^}]*text-align:center/.test(m[1]), 'logo and title centred');
assert(/\.side \.pill\{[^}]*margin:\d+px auto 0/.test(m[1]), 'uplink badge centred');
assert(/<p id="subtitle">/.test(side[1]), 'subtitle stays in the header markup');
/* agent instructions: announced in <head> only, no visible line; the firmware details close the sidebar */
assert(html.slice(0, html.indexOf('</head>')).includes('<link rel="alternate" type="text/plain" href="/llms.txt" title="Instructions for agents">'), 'llms.txt announced in head');
assert(!/<footer|Instructions for agents:/.test(html) && !/footer/.test(css), 'no footer line');
assert(/\.side #subtitle\{order:9;margin:auto 0 0;/.test(m[1]), 'firmware details at the bottom of the sidebar');
assert(/\.side header h1\{[^}]*overflow-wrap:anywhere/.test(m[1]), 'a long device name wraps, the sidebar does not widen');
/* phone: the client cards fit the screen, without the minimum width of the scrolling tables */
assert(/@media \(max-width:760px\)\{[^@]*#cl-table\{min-width:0\}/.test(css), 'client cards no wider than a phone');
/* phone: the interfaces table stacks each row, with a label on every value */
assert(/@media \(max-width:760px\)\{\n#dev-table thead\{display:none\}[^@]*#dev-table\{min-width:0\}/.test(css), 'interfaces table no wider than a phone');
['Receiving', 'Sending', 'Received', 'Sent'].forEach((l, i) => {
  assert(css.includes('#dev-ifs td:nth-child(' + (i + 2) + ")::before{content:'" + l + "'}"), 'phone label ' + l);
  assert(html.includes('<th>' + l + '</th>'), 'same text as the column header ' + l);
});
console.log('ui_layout_test: PASS');
