// What a run of the self-test found (src/core/AutoTest.h, tools/dev/autotest.ps1), as Markdown:
//
//   node tools/autotest-report.mjs <autotest.log> [report.md]
//
// A crash counts as confirmed when the option, tried again alone, ended the game again; with a clean second try it's
// "only once", and the cause may have been another.
import { readFileSync, writeFileSync } from "node:fs";
import { pathToFileURL } from "node:url";

export function readRun(log) {
  const run = { results: new Map(), left: [], menu: [], done: false, starts: 0, open: null };
  for (const line of log.split("\n")) {
    const [, kind, ...rest] = line.replace(/\r$/, "").split("\t");
    if (kind === "start") run.starts++;
    else if (kind === "done") run.done = true;
    else if (kind === "left") run.left.push({ key: rest[0], why: rest[1] });
    else if (kind === "menu") {
      const number = (name) => Number((rest.find((part) => part.startsWith(name + "=")) ?? "").slice(name.length + 1));
      run.menu.push({ what: rest[0], fps: number("fps"), updates: number("updates"), front: rest.includes("front=yes") });
    } else if (kind === "try") run.open = { key: rest[1], value: rest[2] ?? "" };
    else if (kind === "stopped") run.open = null;
    else if (kind === "end") {
      const [round, key, value, result, text = ""] = rest;
      const id = `${key}\t${value}`;
      const each = run.results.get(id) ?? { key, value };
      each[round === "2" ? "again" : "first"] = { result, text };
      run.results.set(id, each);
      run.open = null;
    }
  }
  return run;
}

const ENDED = new Set(["crashed", "froze"]);
const mean = (list) => (list.length ? list.reduce((a, b) => a + b, 0) / list.length : NaN);

export function sort(run) {
  const groups = { confirmed: [], once: [], unsure: [], trouble: [], noEffect: [], refused: [], worked: [], ran: [] };
  for (const each of run.results.values()) {
    const first = each.first ?? each.again;
    if (each.again && ENDED.has(each.again.result)) groups.confirmed.push(each);
    else if (ENDED.has(first.result)) (each.again ? groups.once : groups.unsure).push(each);
    else {
      const group = { trouble: "trouble", "no-effect": "noEffect", refused: "refused", worked: "worked" }[first.result] ?? "ran";
      groups[group].push(each);
    }
  }
  return groups;
}

export function report(log) {
  const run = readRun(log);
  const groups = sort(run);
  const cell = (text) => text.replace(/\|/g, "/");
  const table = (title, note, list) => {
    if (!list.length) return "";
    const rows = list.map((each) => `| ${cell(each.key)} | ${cell(each.value)} | ${cell((each.again ?? each.first).text || each.first?.text || "")} |`);
    return `\n## ${title} (${list.length})\n\n${note}\n\n| Option | Value | What was said |\n|---|---|---|\n${rows.join("\n")}\n`;
  };
  let text = `# ViceX self-test\n\n${run.results.size} tries in ${run.starts} starts of the game${run.done ? "" : "; **not finished**"}.\n`;
  text += "\nThis is a machine's view: \"ran\" means the game went on and nothing complained, not that it looks right.\n";
  text += table("Ends the game, confirmed", "It ended or stopped the game again when tried alone.", groups.confirmed);
  text += table("Ended the game only once", "Fine when tried alone: another option may be the cause.", groups.once);
  text += table("Ended the game, not tried again yet", "The run stopped before its second try.", groups.unsure);
  text += table("Said it couldn't", "ViceX or the game's side reported a problem.", groups.trouble);
  text += table("No effect seen", "What it should change didn't change.", groups.noEffect);
  text += table("Had nothing to work on", "It asked for something the test didn't have, or the game wasn't ready.", groups.refused);
  text += table("Worked, measured", "What it should change changed.", groups.worked);
  text += table("Ran, effect not measured", "For a person to look at.", groups.ran);
  if (run.menu.length) {
    text += "\n## The menu's cost, in the game\n\n| Menu | Game's FPS (its title) | Updates a second | Samples | In front |\n|---|---|---|---|---|\n";
    for (const what of ["closed", "open", "moving"]) {
      const samples = run.menu.filter((each) => each.what === what);
      if (!samples.length) continue;
      const fps = mean(samples.map((each) => each.fps).filter((value) => value > 0));
      const shown = Number.isNaN(fps) ? "not known" : fps.toFixed(1);
      text += `| ${what} | ${shown} | ${mean(samples.map((each) => each.updates)).toFixed(1)} | ${samples.length} | ${samples.every((each) => each.front) ? "yes" : "no"} |\n`;
    }
  }
  if (run.left.length) {
    text += `\n## Not tried (${run.left.length})\n\n`;
    for (const why of new Set(run.left.map((each) => each.why))) {
      const keys = run.left.filter((each) => each.why === why).map((each) => each.key);
      text += `- **${why}** (${keys.length}): ${keys.slice(0, 60).join(", ")}${keys.length > 60 ? "..." : ""}\n`;
    }
  }
  return text;
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  const [source, target] = process.argv.slice(2);
  if (!source) throw new Error("node tools/autotest-report.mjs <autotest.log> [report.md]");
  const text = report(readFileSync(source, "utf8"));
  if (target) writeFileSync(target, text);
  const groups = sort(readRun(readFileSync(source, "utf8")));
  console.log(Object.entries(groups).map(([name, list]) => `${name} ${list.length}`).join(", ") + (target ? `\n${target}` : ""));
}
