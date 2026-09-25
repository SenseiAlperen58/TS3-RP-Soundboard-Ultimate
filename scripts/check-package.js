#!/usr/bin/env node
/**
 * check-package.js - verifies the contents of an installed / unpacked plugin
 * package, and the metadata consistency of the source tree it was built from.
 *
 * Why this exists: most of the install() rules in CMakeLists.txt are marked
 * OPTIONAL (Qt DLLs, the Qt platform plugin, ffmpeg, the MinGW runtime). When a
 * build machine is missing one of them, CMake stays silent and produces a
 * .ts3_plugin that installs cleanly and then misbehaves on the user's machine.
 * Nothing else in the repo notices. This does.
 *
 * Usage:  node scripts/check-package.js <install-prefix>
 *         <install-prefix> is a directory containing package.ini and plugins/
 *         (either a `cmake --install` prefix or an unzipped .ts3_plugin).
 *
 * Run without an argument it performs the source-tree checks only.
 */

'use strict';

const fs = require('fs');
const path = require('path');

const repoRoot = path.resolve(__dirname, '..');
const prefix = process.argv[2] ? path.resolve(process.argv[2]) : null;

const failures = [];
let checks = 0;

function check(name, condition, detail) {
  checks += 1;
  if (condition) {
    console.log(`  [ ok ] ${name}`);
  } else {
    console.log(`  [FAIL] ${name}${detail ? ` - ${detail}` : ''}`);
    failures.push(name);
  }
}

function readRepoFile(relative) {
  return fs.readFileSync(path.join(repoRoot, relative), 'utf8');
}

function fileSize(absolute) {
  try {
    const stat = fs.statSync(absolute);
    return stat.isFile() ? stat.size : -1;
  } catch {
    return -1;
  }
}

// ---------------------------------------------------------------------------
// Source tree: the metadata that has to agree across four files
// ---------------------------------------------------------------------------

const cmake = readRepoFile('CMakeLists.txt');
const pkgJson = JSON.parse(readRepoFile('package.json'));
const packageIniTemplate = readRepoFile('src/package.ini.in');

const cmakeVersion = (cmake.match(/project\([^)]*VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)/) || [])[1];
const apiVersionMatch = (cmake.match(/^set\(RPSU_TS3_API_VERSION\s+(\d+)\)/m) || [])[1];

console.log('source tree');

check('CMakeLists.txt declares a project version', Boolean(cmakeVersion));
check(
  `package.json version matches CMake (${pkgJson.version} == ${cmakeVersion})`,
  pkgJson.version === cmakeVersion,
  `package.json=${pkgJson.version} CMakeLists=${cmakeVersion}`
);

check(
  'CMakeLists.txt defines RPSU_TS3_API_VERSION',
  Boolean(apiVersionMatch),
  'the TeamSpeak plugin API version must have exactly one definition'
);

check(
  'src/version.h.in forwards RPSU_TS3_API_VERSION',
  /#define\s+RPSU_TS3_API_VERSION\s+@RPSU_TS3_API_VERSION@/.test(readRepoFile('src/version.h.in'))
);

check(
  'src/package.ini.in takes APIVERSION from CMake',
  /^APIVERSION\s*=\s*@RPSU_TS3_API_VERSION@\s*$/m.test(packageIniTemplate),
  'a hardcoded APIVERSION drifts from the value the DLL reports'
);

// The number must not be hardcoded anywhere else, or a bump half-applies: the
// DLL reports one value and package.ini claims another, and the TeamSpeak
// installer rejects the package while the DLL alone would have loaded fine.
for (const source of ['src/plugin.cpp', 'src/plugin_loader.c']) {
  const text = readRepoFile(source);
  const hardcoded = text.match(/\bapiVersion\b[^\n]*\b26\b|=\s*26\s*;/gi) || [];
  check(
    `${source} does not hardcode the API version`,
    hardcoded.length === 0,
    hardcoded.join(' | ')
  );
}

check(
  'src/package.ini.in has exactly one Description line',
  (packageIniTemplate.match(/^Description\s*=/gm) || []).length === 1,
  'the TeamSpeak installer rejects multiline descriptions'
);

check(
  'CMakeLists.txt links the loader against the static CRT',
  /set_property\(TARGET \$\{PLUGIN_NAME\} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded\$/.test(cmake),
  'a dynamically linked loader breaks when the TeamSpeak client updates its bundled runtime DLLs'
);

if (!prefix) {
  console.log('\nno install prefix given - skipping package content checks');
  finish();
}

// ---------------------------------------------------------------------------
// Package contents
// ---------------------------------------------------------------------------

const SUPPORT = path.join('plugins', 'rp_soundboard_ultimate');

/** Files whose absence makes the plugin broken or degraded on a user machine. */
const required = [
  ['package.ini', 'package.ini'],
  [path.join('plugins', 'rp_soundboard_ultimate_win64.dll'), 'the DLL TeamSpeak loads'],
  [path.join(SUPPORT, 'rp_soundboard_ultimate_runtime.bin'), 'the Qt runtime'],
  [path.join(SUPPORT, 'rpsu_ui_preview.exe'), 'the safe-mode dashboard'],
  [path.join(SUPPORT, 'platforms', 'qwindows.dll'), 'the Qt platform plugin - without it the UI never shows'],
  [path.join(SUPPORT, 'ffmpeg.exe'), 'audio decoding'],
  [path.join(SUPPORT, 'ffprobe.exe'), 'audio probing'],
  [path.join(SUPPORT, 'yt-dlp.exe'), 'YouTube import'],
];

/** One of each group must be present. */
const requiredGroups = [
  [['Qt5Core.dll'], 'Qt Core'],
  [['Qt5Gui.dll'], 'Qt Gui'],
  [['Qt5Widgets.dll'], 'Qt Widgets'],
  [['Qt5Network.dll'], 'Qt Network'],
  [['vcruntime140.dll', 'libgcc_s_seh-1.dll'], 'the C runtime for the Qt runtime .bin'],
];

// TeamSpeak 3.6 hosts Qt 5.15. A Qt 6 runtime has no QApplication of its own
// and qFatal()s the whole client the moment the soundboard window is opened.
const forbidden = [
  ['Qt6Core.dll', 'runtime built against Qt 6 - TeamSpeak crashes when the window opens'],
];

console.log(`\npackage contents (${prefix})`);

for (const [relative, why] of required) {
  const size = fileSize(path.join(prefix, relative));
  check(`${relative} present`, size > 0, size === -1 ? `missing - needed for ${why}` : 'empty file');
}

for (const [candidates, why] of requiredGroups) {
  const found = candidates.find((name) => fileSize(path.join(prefix, SUPPORT, name)) > 0);
  check(
    `${candidates.join(' or ')} present`,
    Boolean(found),
    `missing - needed for ${why}`
  );
}

for (const [name, why] of forbidden) {
  check(`${name} absent`, fileSize(path.join(prefix, SUPPORT, name)) === -1, why);
}

// ---------------------------------------------------------------------------
// package.ini, as the TeamSpeak installer parses it
// ---------------------------------------------------------------------------

console.log('\npackage.ini');

const iniPath = path.join(prefix, 'package.ini');
if (fileSize(iniPath) > 0) {
  const ini = fs.readFileSync(iniPath, 'utf8');
  const field = (key) => {
    const m = ini.match(new RegExp(`^${key}\\s*=\\s*(.*)$`, 'm'));
    return m ? m[1].trim() : null;
  };

  check(`APIVERSION is ${apiVersionMatch}`, field('APIVERSION') === apiVersionMatch, `got ${field('APIVERSION')}`);
  check('Platforms is win64', field('Platforms') === 'win64', `got ${field('Platforms')}`);
  check('Type is Plugin', field('Type') === 'Plugin', `got ${field('Type')}`);
  check('Name is set', Boolean(field('Name')));

  const version = field('Version');
  check(
    `Version encodes ${cmakeVersion} (got ${version})`,
    Boolean(version) && version.replace(/^v/, '').startsWith(cmakeVersion),
    'the package would be published under the wrong version'
  );
  check(
    'exactly one Description line',
    (ini.match(/^Description\s*=/gm) || []).length === 1,
    'the TeamSpeak installer rejects multiline descriptions'
  );
} else {
  check('package.ini is readable', false, 'file missing or empty');
}

finish();

function finish() {
  console.log('');
  if (failures.length > 0) {
    console.log(`check-package: FAILED (${failures.length}/${checks} checks)`);
    for (const name of failures) {
      console.log(`  - ${name}`);
    }
    process.exit(1);
  }
  console.log(`check-package: OK (${checks} checks)`);
  process.exit(0);
}
