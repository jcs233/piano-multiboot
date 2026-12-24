// SPDX-License-Identifier: BSD-2-Clause-Patent
// Optional: node tests/test_webui.cjs (requires Playwright + Chromium). No device access.
const { chromium } = require('playwright');
const assert = require('node:assert/strict');
const { pathToFileURL } = require('node:url');
const { resolve } = require('node:path');
const url = pathToFileURL(resolve(__dirname, '../module/webroot/index.html')).href;

async function test(browser) {
  const page = await browser.newPage({ locale: 'zh-CN', reducedMotion: 'reduce', viewport: { width: 1180, height: 750 } });
  page.setDefaultTimeout(4000);
  const errors = [];
  page.on('pageerror', e => errors.push(e.message));
  page.on('request', r => { if (!r.url().startsWith('file:')) errors.push(r.url()); });
  const shot = async (name) => {
    if (process.env.PIANO_SCREENSHOTS) await page.screenshot({ path: resolve(process.env.PIANO_SCREENSHOTS, `${name}.png`), fullPage: true });
  };
  const checkWidth = async () => assert(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth));
  await page.goto(url);
  await page.waitForSelector('#toast.err');
  await shot('web-unavailable');
  assert.equal(await page.isVisible('#btn-reboot'), false);
  assert.equal(await page.isVisible('.mode-empty'), false);
  await page.addInitScript(() => {
    Object.defineProperty(screen.orientation, 'angle', { configurable: true, value: 90 });
    const entries = [
      { id: 0, icon: 'android', kind: 'android', name: 'ANDROID' },
      { id: 1, icon: 'windows', kind: 'auxos', name: 'WINDOWS', payload_bytes: 14800000 },
      { id: 2, icon: 'linux', kind: 'uefi_sunuefi', name: 'LINUX', payload_bytes: 6300000 },
    ];
    const state = window.device = {
      wrapped: true, generation: 'g1', sequence: 1, slot: '_a', target: 0, target_name: 'menu',
      entries, kernel_matches_running: true, same_entries: true, same_selector: true, same_pogo: true,
      usb_charger_mode: true, menu_lang: 'zh', menu_rotation: 'auto:0', boot_used_bytes: 72440000, boot_max_bytes: 100663296,
      config_entries: entries.slice(1).map(e => ({ ...e, source_label: e.id === 1 ? 'AuxiliaryOS.img' : 'SunUEFI.uefi' })),
    };
    window.calls = [];
    window.ksu = { exec(cmd, _, cb) {
      const action = cmd.split(' ')[2];
      const reply = obj => window[cb](0, JSON.stringify(obj), '');
      window.calls.push(cmd);
      if (action === 'fast-status') reply({ ...state, needs_deep_check: true });
      else if (action === 'quick-status' && !window.finishCheck) window.finishCheck = () => reply(state);
      else if (action === 'quick-status') reply(state);
      else if (action === 'switch') {
        state.target = 2;
        state.target_name = 'windows';
        const pref = cmd.match(/'(zh|en)'/);
        const angle = cmd.match(/'((?:auto:)?(?:0|90|180|270))'$/);
        if (angle) state.menu_rotation = angle[1];
        if (pref) state.menu_lang = pref[1];
        reply(state);
      }
      else if (action === 'set-usb-charger') { state.usb_charger_mode = false; reply(state); }
      else if (action === 'browse-dir') reply({ files: [{ name: 'Demo.uefi', path: '/sdcard/Download/Demo.uefi', bytes: 102400 }] });
      else if (action === 'inspect-uefi') reply({ valid: true, source_format: 'uefi', suggested_name: 'DEMO', file_bytes: 102400 });
      else throw Error('Unexpected command: ' + cmd);
    } };
  });
  await page.reload();
  await page.waitForFunction(() => !!window.finishCheck);
  const selected = () => page.getAttribute('[role=radio][aria-checked=true]', 'data-target');
  await page.focus('[role=radio][aria-checked=true]');
  await page.keyboard.press('ArrowDown');
  await page.evaluate(() => window.finishCheck());
  await page.waitForSelector('#status-sync-lbl', { state: 'hidden' });
  assert.equal(await selected(), 'entry:0');
  await page.click('[data-target=menu]');
  const selectedLanguage = () => page.getAttribute('[data-menu-lang][aria-pressed=true]', 'data-menu-lang');
  assert.equal(await selectedLanguage(), 'zh');
  assert.equal(await page.inputValue('#menu-rotation'), 'auto');
  await shot('web-boot');
  await page.selectOption('#menu-rotation', '270');
  assert(await page.isVisible('#rotation-draft'));
  await page.click('[data-menu-lang=en]');
  assert(await page.isVisible('#menu-lang-draft'));
  assert.equal(await page.evaluate(() => calls.length), 2);
  await page.click('[data-target="entry:1"]');
  await page.click('#chk-usb-charger');
  await page.waitForSelector('#toast.ok');
  assert.equal(await selected(), 'entry:1');
  assert.equal(await selectedLanguage(), 'en');
  await page.click('#btn-reboot');
  assert.match(await page.innerText('#modal-body'), /270°/);
  assert.match(await page.innerText('#modal-body'), /English/);
  assert.match(await page.innerText('#modal-body'), /WINDOWS/);
  await page.keyboard.press('Escape');
  await page.waitForTimeout(380); // Touch-through guard on closing sheets.
  assert.equal(await page.evaluate(() => calls.some(c => c.includes('switch-reboot'))), false);
  await page.click('#btn-save');
  await page.waitForFunction(() => document.getElementById('chip-route').textContent === 'WINDOWS');
  assert.match(await page.evaluate(() => calls.at(-1)), /switch 'entry:1' 'en' '270'$/);
  assert.equal(await page.isVisible('#rotation-draft'), false);
  assert.equal(await page.inputValue('#menu-rotation'), '270');
  await page.selectOption('#menu-rotation', 'auto');
  await page.click('#btn-save');
  await page.waitForFunction(() => device.menu_rotation === 'auto:90');
  assert.match(await page.evaluate(() => calls.at(-1)), /switch 'entry:1' '' 'auto:90'$/);
  assert.equal(await page.isVisible('#menu-lang-draft'), false);
  await page.click('#btn-refresh');
  await page.waitForSelector('#btn-refresh:enabled');
  assert.equal(await selectedLanguage(), 'en');
  await page.click('#tab-entries');
  await page.emulateMedia({ colorScheme: 'dark' });
  await shot('web-entries');
  assert.equal(await page.innerText('#cap-pct'), '72%');
  await page.click('#btn-add-entry');
  await page.click('#btn-pick-new');
  await page.click('.p-item');
  await page.waitForSelector('#add-form');
  await page.fill('#inp-entry-name', 'ANDROID');
  assert(await page.isDisabled('#btn-confirm-add'));
  await page.fill('#inp-entry-name', 'DEMO');
  assert(await page.isEnabled('#btn-confirm-add'));
  await page.setViewportSize({ width: 390, height: 810 });
  await shot('web-import');
  await page.keyboard.press('Escape');
  await page.waitForTimeout(380);
  await page.click('#tab-boot');
  await shot('web-mobile');
  await page.click('#btn-lang');
  assert.equal(await page.getAttribute('html', 'lang'), 'en');
  await page.evaluate(() => {
    for (let id = 3; id < 6; ++id) device.entries.push({ id, name: 'WWWWWWWWWWWWWW' + id, kind: 'uefi_raw', icon: 'uefi', hidden: true });
  });
  await page.click('#btn-refresh');
  await page.waitForSelector('#btn-refresh:enabled');
  assert.equal(await page.locator('[role=radio]').count(), 7);
  for (const width of [320, 375, 600, 768, 800, 1024, 1280]) {
    await page.setViewportSize({ width, height: 800 });
    await checkWidth();
    if (width === 375) await shot('web-six');
    await page.click('#tab-entries');
    await checkWidth();
    assert(await page.isDisabled('#btn-add-entry'));
    await page.click('#tab-boot');
  }
  await page.evaluate(() => { device.same_selector = false; });
  await page.click('#btn-refresh');
  await page.waitForSelector('#btn-refresh:enabled');
  assert(await page.isDisabled('#menu-rotation'));
  assert(await page.isDisabled('[data-menu-lang=en]'));
  assert(await page.isDisabled('[data-menu-lang=zh]'));
  await page.evaluate(() => Object.assign(device, { same_selector: true, wrapped: false, ota_state: 'not_installed', entries: [], config_entries: [] }));
  await page.click('#btn-refresh');
  await page.waitForSelector('.mode-empty');
  assert.equal(await page.isVisible('#btn-save'), false);
  assert.equal(await page.isVisible('#menu-lang-row'), false);
  assert.equal(await page.isVisible('#rotation-row'), false);
  await shot('web-stock');
  assert.equal(await page.isVisible('#btn-ota-action'), false);
  await page.click('.mode-empty button');
  assert(await page.isVisible('#btn-add-entry'));
  await shot('web-empty');
  assert.deepEqual(errors, []);
  console.log('WebUI checks passed');
}

(async () => {
  const browser = await chromium.launch({ executablePath: process.env.CHROMIUM_PATH });
  try { await test(browser); } finally { await browser.close(); }
})().catch(err => { console.error(err); process.exitCode = 1; });
