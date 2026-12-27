// The self-test's report (tools/autotest-report.mjs) from a made-up log.
import assert from "node:assert/strict";
import { readRun, report, sort } from "../tools/autotest-report.mjs";

const end = (round, key, value, result, text = "") => `9\tend\t${round}\t${key}\t${value}\t${result}\t${text}\tfps=60.0\tmicros=5.0`;
const log = [
  "1\tstart", "1\tleft\tPlayer/Add cash\tit stays in the save", "2\tmenu\tclosed\tfps=60.0\tupdates=60.0\tfront=yes",
  "3\tmenu\topen\tfps=-1.0\tupdates=58.0\tfront=no",
  end(1, "A/fine", "on", "ran"), end(1, "A/measured", "3", "worked"), end(1, "A/said", "", "trouble", "it couldn't | twice"),
  end(1, "A/nothing", "", "no-effect"), end(1, "A/asks", "", "refused", "Get in first"),
  end(1, "A/bad", "on", "crashed"), end(1, "A/near", "on", "ran"), end(1, "A/unlucky", "", "froze"), end(1, "A/last", "", "crashed"),
  "9\tstart", end(2, "A/bad", "on", "crashed"), end(2, "A/near", "on", "ran"), end(2, "A/unlucky", "", "ran"), "9\ttry\t1\tA/open\ton",
].join("\r\n");
const names = (list) => list.map((each) => each.key);
const groups = sort(readRun(log));
assert.deepEqual(names(groups.confirmed), ["A/bad"]);
assert.deepEqual(names(groups.once), ["A/unlucky"]);
assert.deepEqual(names(groups.unsure), ["A/last"]);
assert.deepEqual(names(groups.ran), ["A/fine", "A/near"]);
assert.deepEqual([names(groups.worked), names(groups.trouble), names(groups.noEffect), names(groups.refused)],
  [["A/measured"], ["A/said"], ["A/nothing"], ["A/asks"]]);
const text = report(log);
assert.match(text, /\*\*not finished\*\*/);
assert.match(text, /\| A\/said \|  \| it couldn't \/ twice \|/);
assert.match(text, /\| closed \| 60\.0 \| 60\.0 \| 1 \| yes \|/);
assert.match(text, /\| open \| not known \| 58\.0 \| 1 \| no \|/);
assert.match(text, /it stays in the save\*\* \(1\): Player\/Add cash/);
console.log("autotest_report: all checks passed");
