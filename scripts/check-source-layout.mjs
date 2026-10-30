#!/usr/bin/env node
// The C++ source layout gate. Under PrismatiXEngine/ (the engine, the
// applications and the tests):
//
//   - no line is longer than 160 characters, not counting the text of raw
//     string literals (test fixtures and embedded documents are data);
//   - no file is longer than 1,500 lines, except the files listed in
//     scripts/source-layout-allowlist.json, each of which may not grow past
//     the size recorded there. Split a file by responsibility rather than
//     raising its entry; lower or remove an entry when a file shrinks.
//
//   node scripts/check-source-layout.mjs           check
//   node scripts/check-source-layout.mjs --update  rewrite the allow-list with
//                                                  the current sizes of the
//                                                  files it already lists
//
// .clang-format (ColumnLimit 120) is the style for new and edited code; this
// gate only keeps the outliers from coming back.

import {readFile, readdir, writeFile} from "node:fs/promises";
import {dirname, join, relative, resolve, sep} from "node:path";
import {fileURLToPath} from "node:url";

const repositoryRoot = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const engineRoot = join(repositoryRoot, "PrismatiXEngine");
const allowListPath = join(repositoryRoot, "scripts", "source-layout-allowlist.json");
const maxLineLength = 160;
const maxFileLines = 1500;
const extensions = [".c", ".cc", ".cpp", ".h", ".hpp", ".mm"];

async function* sourceFiles(directory) {
    for (const entry of await readdir(directory, {withFileTypes: true})) {
        const path = join(directory, entry.name);
        if (entry.isDirectory()) yield* sourceFiles(path);
        else if (extensions.some((extension) => entry.name.endsWith(extension))) yield path;
    }
}

// The [start, end) character ranges of the raw string literals' text.
function rawStringRanges(text) {
    const ranges = [];
    const opener = /(?:u8|u|U|L)?R"([^()\\\s]{0,16})\(/g;
    let match;
    while ((match = opener.exec(text)) !== null) {
        const before = match.index > 0 ? text[match.index - 1] : "";
        if (/[A-Za-z0-9_]/.test(before)) continue;
        const close = text.indexOf(`)${match[1]}"`, opener.lastIndex);
        if (close < 0) break;
        ranges.push([opener.lastIndex, close]);
        opener.lastIndex = close + match[1].length + 2;
    }
    return ranges;
}

function longLines(text) {
    const ranges = rawStringRanges(text);
    const found = [];
    let offset = 0;
    let range = 0;
    const lines = text.split("\n");
    lines.forEach((line, index) => {
        const start = offset;
        const end = offset + line.length;
        offset = end + 1;
        if (line.length <= maxLineLength) return;
        while (range < ranges.length && ranges[range][1] < start) ++range;
        // The text of a raw literal is data: only the rest of the line counts.
        let data = 0;
        for (let next = range; next < ranges.length && ranges[next][0] < end; ++next)
            data += Math.max(0, Math.min(end, ranges[next][1]) - Math.max(start, ranges[next][0]));
        if (line.length - data > maxLineLength) found.push({line: index + 1, length: line.length - data});
    });
    return found;
}

async function main() {
    const update = process.argv.includes("--update");
    const allowList = JSON.parse(await readFile(allowListPath, "utf8"));
    const allowed = allowList.files;
    const failures = [];
    const sizes = new Map();
    for await (const path of sourceFiles(engineRoot)) {
        const name = relative(repositoryRoot, path).split(sep).join("/");
        const text = (await readFile(path, "utf8")).replace(/\r\n/g, "\n");
        const lineCount = text.endsWith("\n") ? text.split("\n").length - 1 : text.split("\n").length;
        sizes.set(name, lineCount);
        for (const {line, length} of longLines(text))
            failures.push(`${name}:${line}: ${length} characters of code (at most ${maxLineLength})`);
        const budget = allowed[name] ?? maxFileLines;
        if (lineCount > budget) {
            failures.push(allowed[name] === undefined
                ? `${name}: ${lineCount} lines (at most ${maxFileLines}); split it by responsibility`
                : `${name}: ${lineCount} lines, more than the ${budget} it is allowed (scripts/source-layout-allowlist.json)`);
        }
    }
    for (const name of Object.keys(allowed)) {
        if (!sizes.has(name)) failures.push(`scripts/source-layout-allowlist.json lists ${name}, which does not exist`);
        else if (sizes.get(name) <= maxFileLines && !update)
            failures.push(`${name} is within ${maxFileLines} lines now: remove it from scripts/source-layout-allowlist.json`);
    }
    if (update) {
        const files = {};
        for (const name of Object.keys(allowed).sort()) {
            if (sizes.has(name) && sizes.get(name) > maxFileLines) files[name] = sizes.get(name);
        }
        await writeFile(allowListPath, `${JSON.stringify({...allowList, files}, null, 2)}\n`);
        console.log(`Updated ${relative(repositoryRoot, allowListPath)}`);
        return;
    }
    if (failures.length > 0) {
        console.error(failures.join("\n"));
        console.error(`\n${failures.length} source layout problem(s); see scripts/check-source-layout.mjs.`);
        process.exitCode = 1;
        return;
    }
    console.log(`Source layout: ${sizes.size} C++ files within ${maxLineLength} columns and their size budgets.`);
}

await main();
