#!/usr/bin/env node
// Make each lesson's fill-in-the-TODO exercise from the lesson itself.
//
//   node tools/exercises.mjs        (npm run site runs it too)
//
// lessons/NN-name/exercise.json lists the pieces to take out of the lesson's
// files, in order. Each becomes "TODO n" in lessons/NN-name/exercise/, a copy
// of the lesson that builds the same way. The lesson stays the one source:
// a piece that no longer matches the lesson's code stops the build.
//
//   { "steps": [ { "file": "app/main.c", "cut": "<exact text>", "todo": "what to write",
//                  "hint": "optional: a nudge, shown folded under the step" } ] }
//
// The TODO comment takes the place of the cut, with its indentation, followed
// by "keep" if the step has one (what stays of the cut, such as PKGS without
// the library to add). "comment": "//" picks the comment style, for a cut in a
// page's <script>. JSON has no comments, so a cut from a .json file leaves
// nothing behind; the step list in exercise/README.md says where it goes.
//
// Each exercise also gets check.sh, which compares the files the steps change
// with the lesson's and shows only what differs.
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const SKIP = new Set(["README.md", "build", "images", "exercise", "exercise.json", "legacy"]);

function commentFor(file) {
  const name = path.basename(file);
  if (name === "Makefile") return (t) => `# ${t}`;
  if (/\.(c|h|cpp|hpp|js|mjs|css)$/.test(name)) return (t) => `// ${t}`;
  if (/\.html$/.test(name)) return (t) => `<!-- ${t} -->`;
  return null;
}

function wrap(text, width) {
  const lines = [];
  let line = "";
  for (const word of text.split(" ")) {
    if (line && line.length + 1 + word.length > width) {
      lines.push(line);
      line = `   ${word}`;
    } else {
      line = line ? `${line} ${word}` : word;
    }
  }
  return [...lines, line];
}

function makeExercise(lessonDir) {
  const spec = JSON.parse(fs.readFileSync(path.join(lessonDir, "exercise.json"), "utf8"));
  const out = path.join(lessonDir, "exercise");
  const lesson = path.basename(lessonDir);
  fs.rmSync(out, { recursive: true, force: true });
  for (const entry of fs.readdirSync(lessonDir)) {
    if (!SKIP.has(entry)) fs.cpSync(path.join(lessonDir, entry), path.join(out, entry), { recursive: true });
  }

  spec.steps.forEach((step, i) => {
    const n = i + 1;
    const file = path.join(out, step.file);
    const text = fs.readFileSync(file, "utf8");
    const count = text.split(step.cut).length - 1;
    if (count !== 1) {
      throw new Error(`${lesson}/exercise.json step ${n}: the cut appears ${count} times in ${step.file}, not once`);
    }
    const comment = step.comment ? (t) => `${step.comment} ${t}` : commentFor(step.file);
    let replacement = step.keep || "";
    if (comment) {
      const indent = step.cut.match(/^[ \t]*/)[0];
      const lines = wrap(`TODO ${n}: ${step.todo}`, 96 - indent.length).map((l) => `${indent}${comment(l)}`);
      replacement = `${lines.join("\n")}${step.cut.endsWith("\n") || step.keep ? "\n" : ""}${step.keep || ""}`;
    }
    fs.writeFileSync(file, text.replace(step.cut, () => replacement));
  });

  // The lesson builds with -Werror; the exercise must also build with TODOs open.
  const makefile = path.join(out, "app", "Makefile");
  if (fs.existsSync(makefile)) {
    const text = fs.readFileSync(makefile, "utf8");
    if (text.includes(" -Werror")) {
      fs.writeFileSync(
        makefile,
        text.replace(/^((?:CFLAGS|CXXFLAGS).*) -Werror(.*)$/m, "# No -Werror here, so it builds while TODOs are still open.\n$1$2"),
      );
    }
  }

  const hint = (s) =>
    s.hint ? `\n\n   <details><summary>Hint</summary>\n\n   ${s.hint}\n\n   </details>` : "";
  // With hints, a blank line ends each folded block before the next step.
  const steps = spec.steps
    .map((s, i) => `${i + 1}. \`${s.file}\`: ${s.todo}${hint(s)}`)
    .join(spec.steps.some((s) => s.hint) ? "\n\n" : "\n");
  writeCheck(out, [...new Set(spec.steps.map((s) => s.file))]);

  // The lesson's "Build it yourself" section lists the same steps, between markers.
  const readme = path.join(lessonDir, "README.md");
  const lessonText = fs.readFileSync(readme, "utf8");
  const block = /(<!-- exercise-steps -->)[\s\S]*?(<!-- \/exercise-steps -->)/;
  if (block.test(lessonText)) {
    fs.writeFileSync(readme, lessonText.replace(block, (_, start, end) => `${start}\n\n${steps}\n\n${end}`));
  }
  fs.writeFileSync(
    path.join(out, "README.md"),
    `# Exercise: ${lesson}\n\n` +
      `This is the lesson's app with ${spec.steps.length} pieces taken out. ` +
      `Fill in each TODO, then build and install it as in the lesson. ` +
      `The [lesson](../README.md#build-it-yourself) explains each step; the finished code is in [../app](../app).\n\n` +
      `${steps}\n\n` +
      `To compare your files with the lesson's, run \`./check.sh\` in this folder. It shows only the lines that differ.\n\n` +
      `This folder is generated from the lesson by \`tools/exercises.mjs\`; change the lesson and \`exercise.json\`, not these files.\n`,
  );
  return spec.steps.length;
}

// check.sh: each changed file against the lesson's, without the TODO comments
// and the exercise's Makefile change, so only the learner's differences show.
function writeCheck(out, files) {
  const script = `#!/usr/bin/env sh
#
# Compare your files with the lesson's finished code, and show only the lines
# that differ: - is the lesson's line, + is yours. The TODO comments and the
# Makefile's -Werror don't count.
#
#   ./check.sh
#
# Generated by tools/exercises.mjs.

cd "$(dirname "$0")" || exit 1

clean() {
	sed -E -e '\\%^[[:space:]]*(//|#|<!--) TODO [0-9]+:%d' \\
		-e '\\%^[[:space:]]*(//|#|<!--)    [^ ]%d' \\
		-e '/^# No -Werror here/d' -e 's/ -Werror//' "$1"
}

files="${files.join(" ")}"
differ=0
for file in $files; do
	clean "../$file" >/tmp/check-lesson.$$
	clean "$file" >/tmp/check-yours.$$
	if diff -u -b --label "lesson: $file" --label "yours: $file" /tmp/check-lesson.$$ /tmp/check-yours.$$; then
		echo "$file: same as the lesson"
	else
		differ=1
	fi
done
rm -f /tmp/check-lesson.$$ /tmp/check-yours.$$
[ "$differ" -eq 0 ] && echo "All done: your files do the same as the lesson's."
exit "$differ"
`;
  fs.writeFileSync(path.join(out, "check.sh"), script, { mode: 0o755 });
}

export function makeExercises() {
  const lessonsDir = path.join(ROOT, "lessons");
  for (const name of fs.readdirSync(lessonsDir).sort()) {
    const dir = path.join(lessonsDir, name);
    if (fs.existsSync(path.join(dir, "exercise.json"))) {
      console.log(`exercise ${name}: ${makeExercise(dir)} TODOs`);
    }
  }
}

if (process.argv[1] === fileURLToPath(import.meta.url)) makeExercises();
