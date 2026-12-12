"""Replay both plugins through the public librime deployer and session API."""
import argparse
import hashlib
import json
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def command(args, *, success=True, stdin=None):
    result = subprocess.run(args, input=stdin, text=True, capture_output=True, timeout=60)
    if (result.returncode == 0) != success:
        raise AssertionError(f"{args}: {result.returncode}\n{result.stdout}\n{result.stderr}")
    return result.stdout


def check(actual, expected):
    if actual != expected:
        raise AssertionError(f"expected {expected!r}, got {actual!r}")


def counts(file):
    result = {}
    for line in file.read_text(encoding="utf8").splitlines():
        if not line or line.startswith("#"):
            continue
        code, word, value = line.split("\t")
        result[code.rstrip(" "), word] = int(value.split()[0].removeprefix("c="))
    return result


class Fixture:
    def __init__(self, root, package, args):
        self.root = root
        self.user = root / "user"
        self.shared = root / "shared"
        self.user.mkdir()
        shutil.copytree(ROOT / package / "example", self.shared)
        self.deployer, self.runner = args.deployer, args.replay
        self.module = package.replace("-", "_")

    def deploy(self, success=True):
        command([self.deployer, "--build", self.user, self.shared], success=success)

    def replay(self, *operations, profile="weasel"):
        out = command([self.runner, self.shared, self.user, self.module, profile],
                      stdin="\n".join(operations) + "\n")
        result = []
        for line in out.splitlines():
            op, ok, raw, commit, words = line.split("\t")
            result.append((raw, commit, words.split("|") if words else []))
        check(len(result), len(operations))
        return result


def rewrite(root, args):
    f = Fixture(root, "rewrite", args)
    f.deploy()
    image = f.user / "build/rewrite_demo.emoji.rewrite.bin"
    if not image.is_file():
        raise AssertionError("the stock deployer did not compile the active rewriter")
    check(f.replay("type x")[-1][2], ["微笑", "😊"])
    check(f.replay("type y")[-1][2], ["原词"])
    before = image.stat().st_mtime_ns
    f.deploy()
    check(image.stat().st_mtime_ns, before)
    override = f.user / "data/emoji.txt"
    override.parent.mkdir()
    override.write_text("微笑\t🙂\n微笑\t🙂\n", encoding="utf8")
    f.deploy()
    check(f.replay("type x")[-1][2], ["微笑", "🙂"])
    digest = hashlib.sha256(image.read_bytes()).digest()
    override.write_text("missing tab\n", encoding="utf8")
    f.deploy(success=False)
    check(hashlib.sha256(image.read_bytes()).digest(), digest)
    check(f.replay("type x")[-1][2], ["微笑", "🙂"])
    override.unlink()
    schema = f.shared / "rewrite_demo.schema.yaml"
    text = schema.read_text(encoding="utf8")
    # An initially disabled conditional instance still needs a deployable resource.
    text = text.replace("filters: [rewriter@emoji, uniquifier]",
                        "filters: [{name: rewriter@emoji, when: ascii_mode}, uniquifier]")
    text = text.replace("mode: derive", "mode: replace\n  resource: conditional")
    schema.write_text(text, encoding="utf8")
    (image.parent / "rewrite_demo.schema.yaml").unlink()
    f.deploy()
    if not (image.parent / "conditional.rewrite.bin").is_file():
        raise AssertionError("missing resource from conditional prescription")
    check(f.replay("type x")[-1][2], ["微笑"])
    # The default unqualified name also scopes tag matching to the rewriter.
    default = text.replace("filters: [{name: rewriter@emoji, when: ascii_mode}, uniquifier]",
                           "filters: [rewriter, uniquifier]").replace("emoji:\n", "rewriter:\n")
    default = default.replace("resource: conditional", "tags: [punct]")
    schema.write_text(default, encoding="utf8")
    (image.parent / "rewrite_demo.schema.yaml").unlink()
    f.deploy()
    check(f.replay("type x")[-1][2], ["微笑"])
    # Distinct instances may claim a common file only when the compiled stages agree.
    both = text.replace("filters: [{name: rewriter@emoji, when: ascii_mode}, uniquifier]",
                        "filters: [rewriter@emoji, rewriter@alternate, uniquifier]")
    both += "\nalternate:\n  option: true\n  resource: conditional\n  files: [data/emoji.txt]\n"
    schema.write_text(both, encoding="utf8")
    (image.parent / "rewrite_demo.schema.yaml").unlink()
    f.deploy()
    check(f.replay("type x")[-1][2], ["😊"])
    (f.shared / "data/other.txt").write_text("微笑\t😃\n", encoding="utf8")
    schema.write_text(both[:both.rfind("data/emoji.txt")] + "data/other.txt]\n", encoding="utf8")
    (image.parent / "rewrite_demo.schema.yaml").unlink()
    f.deploy(success=False)
    print("PASS rewrite: deploy, edit, reuse, rollback, conditions, tags, shared/conflicting outputs and live candidate order")


def device(f, name, sync):
    f.user = f.root / name
    f.user.mkdir(exist_ok=True)
    (f.user / "installation.yaml").write_text(
        f'installation_id: {name}\nsync_dir: {json.dumps(str(sync))}\n', encoding="utf8")
    f.deploy()


def context_learning(root, args):
    root.mkdir()
    f = Fixture(root, "user-predict", args)
    schema = f.shared / "predict_demo.schema.yaml"
    schema.write_text(schema.read_text().replace("enable_sentence: false", "enable_sentence: true"))
    entries = [
        ("你在", "ni zai"), ("哪里", "na li"), ("你在哪里", "ni zai na li"),
        ("今天", "jin tian"), ("早上", "zao shang"), ("我们", "wo men"), ("去", "qu"),
        ("公园", "gong yuan"), ("散步", "san bu"), ("了", "le"),
        ("𠮷城春夏秋冬南北", "ba"), ("今天早上我们在家吃饭", "jiu"),
    ]
    with (f.shared / "predict_demo.dict.yaml").open("a", encoding="utf8") as fp:
        for word, code in entries:
            fp.write(f"{word}\t{code}\t500\n")
    sync = root / "sync-pair"

    def spoken(code, word):
        return ["type " + code, "pick " + word]

    def learned(device_name):
        return {key: n for key, n in counts(sync / device_name / "predict.userdb.txt").items()
                if key[0].startswith("A;")}

    where = spoken("nali", "哪里")
    start = spoken("nizai", "你在") + where
    meal = spoken("chifan", "吃饭")
    device(f, "A", sync)
    f.replay(*start, *meal, "sync")
    check(learned("A"), {("A;你在", "哪里"): 1, ("A;哪里", "吃饭"): 1, ("A;你在哪里", "吃饭"): 1})
    device(f, "B", sync)
    f.replay("sync")
    for context in (where, start, spoken("nizainali", "你在哪里")):
        check(f.replay(*context)[-1][2], ["吃饭"])
    f.replay(*start, "delete 0", "sync")
    deleted = learned("B")
    check((deleted["A;哪里", "吃饭"], deleted["A;你在哪里", "吃饭"]), (-2, -2))

    sync = root / "sync-undo"
    device(f, "undo", sync)
    f.replay(*start, *meal, "new", *where, *meal, "use 0", "key 65288", "sync")
    check(learned("undo"), {("A;你在", "哪里"): 1, ("A;哪里", "吃饭"): 2})

    sentence = "今天早上我们去公园散步"
    # Only the individual words have dictionary entries for this input.
    whole = spoken("jintianzaoshangwomenqugongyuansanbu", sentence)
    after = spoken("le", "了")
    sync = root / "sync-sentence"
    device(f, "sentence", sync)
    f.replay(*whole, *after, "sync")
    pairs = [("今天", "早上"), ("早上", "我们"), ("今天早上", "我们"),
             ("我们", "去"), ("早上我们", "去"), ("去", "公园"), ("我们去", "公园"),
             ("公园", "散步"), ("去公园", "散步"), ("散步", "了"), ("公园散步", "了")]
    check(learned("sentence"), {("A;" + prev, word): 1 for prev, word in pairs})
    check(f.replay(*whole)[-1][2], ["了"])
    sync = root / "sync-segments"
    device(f, "segments", sync)
    segmented = f.replay("type nizainali", "pick 你在", "pick 哪里", *meal, "sync")
    check([row[1] for row in segmented[1:3]], ["", "你在哪里"])
    check(learned("segments"), {("A;你在", "哪里"): 1, ("A;哪里", "吃饭"): 1, ("A;你在哪里", "吃饭"): 1})
    sync = root / "sync-rollback"
    device(f, "rollback", sync)
    f.replay(*whole, "key 65288", "sync")
    check(learned("rollback"), {})
    # Repeated edges within one commit have a single original value to restore.
    f.replay(*spoken("ququququ", "去去去去"), "key 65288", "key 65288", "sync")
    check(learned("rollback"), {})
    f.replay(*spoken("ququququ", "去去去去"), "sync")
    check(learned("rollback"), {("A;去", "去"): 3, ("A;去去", "去"): 2})
    sync = root / "sync-length"
    device(f, "length", sync)
    f.replay(*spoken("ba", "𠮷城春夏秋冬南北"), *after, "new",
             *spoken("jiu", "今天早上我们在家吃饭"), *where, *after, "sync")
    check(learned("length"), {("A;𠮷城春夏秋冬南北", "了"): 1, ("A;哪里", "了"): 1})

    # The configured character limit applies to dynamic keys, including old
    # synchronized keys. Static verse lookup still sees the entire commit.
    schema.write_text(schema.read_text().replace("max_context_length: 8", "max_context_length: 3"))
    sync = root / "sync-sentence"
    poetry = sync / "verse/predict.userdb.txt"
    poetry.parent.mkdir()
    poetry.write_text("# Rime user dictionary\n#@/db_name\tpredict\n#@/db_type\tuserdb\n"
                      f"S;{sentence}\t回家休息\tc=1 d=0 t=0\n"
                      "A;公园散步\t旧长上文\tc=20 d=0 t=0\n"
                      "A;公园\t散步\tc=-10 d=0 t=0\n", encoding="utf8")
    device(f, "limit", sync)
    f.replay("sync")
    checked = f.replay(*whole, "pick 回家休息", "sync")
    check(checked[-3][2], ["回家休息", "了"])
    check(learned("limit")["A;公园", "散步"], -10)
    if any(word == "回家休息" for _, word in learned("limit")):
        raise AssertionError("learned a static continuation inside dynamic history")
    sync = root / "sync-limited-keys"
    device(f, "limited-keys", sync)
    f.replay(*start, *meal, "sync")
    check(learned("limited-keys"), {("A;你在", "哪里"): 1, ("A;哪里", "吃饭"): 1})

    # A filter can turn a Sentence into completely different visible text.
    # Its original word boundaries cannot be applied to the replacement.
    cc = f.shared / "opencc"
    cc.mkdir()
    (cc / "visible.txt").write_text(f"{sentence}\t远行\n", encoding="utf8")
    dictionary = {"type": "text", "file": "visible.txt"}
    (cc / "visible.json").write_text(json.dumps({
        "name": "visible", "segmentation": {"type": "mmseg", "dict": dictionary},
        "conversion_chain": [{"dict": dictionary}]}), encoding="utf8")
    converted = schema.read_text().replace("  filters: [", "  filters: [simplifier, ")
    converted = converted.replace("switches:\n", "switches:\n  - {name: simplification, reset: 1}\n")
    schema.write_text(converted + "\nsimplifier:\n  opencc_config: visible.json\n")
    sync = root / "sync-converted"
    device(f, "converted", sync)
    f.replay(*spoken("jintianzaoshangwomenqugongyuansanbu", "远行"), *after, "sync")
    check(learned("converted"), {("A;远行", "了"): 1})


def terminal_learning(root, args):
    f = Fixture(root, "user-predict", args)
    schema = f.shared / "predict_demo.schema.yaml"
    default = schema.read_text().replace("'?': '？'", "'?': ['？', '！']\n    '@': {commit: '@'}")
    schema.write_text(default)
    with (f.shared / "predict_demo.dict.yaml").open("a", encoding="utf8") as fp:
        fp.write("好吗\thao ma\t500\n回家\thui jia\t500\n好吗？\twen\t500\n")
    meal = ["type chifan", "pick 吃饭"]
    particle = ["type ma", "pick 吗"]
    home = ["type huijia", "pick 回家"]
    okay = ["type haoma", "pick 好吗"]

    def isolated(name):
        sync = root / name
        device(f, name + "-device", sync)
        return sync / (name + "-device") / "predict.userdb.txt"

    def history(snapshot):
        return {key: n for key, n in counts(snapshot).items() if key[0].startswith("A;")}

    snapshot = isolated("terminal")
    rows = f.replay(*meal, "key 44", *home, "new", *meal, *particle, "key 63", "pick ？",
                    "key 33", *home, "sync")
    check((rows[2][1], rows[10][1], rows[11][1]), ("，", "", "？"))
    check(history(snapshot), {("A;吃饭", "吗"): 1, ("A;吗", "？"): 1, ("A;吃饭吗", "？"): 1})
    check(f.replay(*particle, "pick ？")[-1], ("", "？", []))
    # The same physical key can be canceled or produce a different mark.
    snapshot = isolated("mixed")
    rows = f.replay("type haoma", "key 63", "pick ！", "new", *okay, "key 63", "key 65307",
                    "new", "type haoma", "key 46", *home, "sync")
    check((rows[2][1], rows[10][1]), ("好吗！", "好吗。"))
    check(history(snapshot), {("A;好吗", "！"): 1, ("A;好吗", "。"): 1})
    check(f.replay("type wen", "pick 好吗？", "sync")[1][1:], ("好吗？", []))
    check(history(snapshot)[("A;好吗", "？")], 1)
    snapshot = isolated("boundary")
    f.replay(*okay, "key 64", *home, "new", *okay, "key 59 1", *home,
             "new", *okay, "key 33", "key 65288", *home, "sync")
    check(history(snapshot), {("A;好吗", "回家"): 1})

    # Import, ignore stale ineligible symbols, and honor manual deletion.
    sync = root / "terminal"
    seed = sync / "seed/predict.userdb.txt"
    seed.parent.mkdir()
    seed.write_text("# Rime user dictionary\n#@/db_name\tpredict\n#@/db_type\tuserdb\n"
                    "A;吃饭\t，\tc=100 d=0 t=0\nA;吗\t@\tc=100 d=0 t=0\n"
                    "A;好吗\t。\tc=30 d=0 t=0\nS;回家\t！\tc=8 d=0 t=0\n")
    device(f, "receiver", sync)
    rows = f.replay("sync", *meal, *particle, "delete 0", "new", *meal, *particle,
                    "key 63", "pick ？", "sync")
    check(rows[2][2], ["吗"])
    check(rows[4][2], ["？"])
    check(history(sync / "receiver/predict.userdb.txt")[("A;吗", "？")], -2)
    check(f.replay(*home, "pick ！", "sync")[-2], ("", "！", []))
    check(("A;回家", "！") in history(sync / "receiver/predict.userdb.txt"), False)

    # Both enabled modes share the policy. A symbol omitted by the user still
    # breaks the context. A custom preceding character can allow another word.
    schema.write_text(default.replace("reset: 2", "reset: 1") +
                      "  terminal_symbols: ['，']\n  terminal_particles: 饭\n")
    snapshot = isolated("custom")
    f.replay(*meal, "key 44", *home, "new", *okay, "key 44", *home, "new",
             *meal, "key 46", *home, "sync")
    check(history(snapshot), {("A;吃饭", "，"): 1})
    schema.write_text(default + "  terminal_symbols: []\n")
    snapshot = isolated("disabled-symbols")
    f.replay(*okay, "key 33", *home, "sync")
    check(history(snapshot), {})
    device(f, "hidden", root / "terminal")
    check(f.replay("sync", *okay)[-1][2], [])


def predict(root, args):
    f = Fixture(root, "user-predict", args)
    sync = root / "sync"
    poetry = sync / "example-poetry"
    poetry.mkdir(parents=True)
    shutil.copyfile(f.shared / "predict.userdb.txt", poetry / "predict.userdb.txt")
    with (poetry / "predict.userdb.txt").open("a", encoding="utf8") as fp:
        fp.write("A;测试\t一下\tc=1 d=0 t=0\nA;测试\t依下\tc=100 d=0 t=0\n"
                 "A;想\t迟饭\tc=900 d=0 t=0\n")
    whole = ["type woxiang", "pick 我想"]
    split = ["type wo", "pick 我", "type xiang", "pick 想"]
    meal = ["type chifan", "pick 吃饭"]
    device(f, "A", sync)
    train = f.replay(*split, *meal, "sync")
    check(train[-2][1], "吃饭")
    dump = counts(sync / "A/predict.userdb.txt")
    check({k: v for k, v in dump.items() if k[1] == "吃饭"},
          {("A;想", "吃饭"): 1, ("A;我想", "吃饭"): 1})
    check(f.replay(*whole)[-1], ("", "我想", ["吃饭"]))
    device(f, "B", sync)
    check(f.replay("sync", *whole)[-1], ("", "我想", ["吃饭"]))
    check(f.replay(*split)[-1], ("", "想", ["吃饭", "迟饭"]))
    check(f.replay("type shushan", "pick 书山", "type youlu", "pick 有路")[-1],
          ("", "有路", ["勤为径"]))
    check(f.replay("type shushanyoulu", "pick 书山有路", "pick 勤为径")[-1],
          ("", "勤为径", []))
    check(f.replay("type chuangqianmingyueguang", "pick 床前明月光")[-1],
          ("", "床前明月光", ["疑是地上霜"]))
    check(f.replay(*whole, "key 49")[-1][1], "吃饭")
    check(f.replay(*whole, "key 32")[-1][1], "吃饭")
    check(f.replay(*whole, "key 32", profile="trime")[-1], ("", " ", []))
    check(f.replay(*whole, "key 49", profile="trime")[-1][2], [])
    check(f.replay(*whole, "key 65307")[-1], ("", "", []))
    check(f.replay(*whole, "new", *whole, "use 0")[-1][2], ["吃饭"])
    # Both live windows select the second choice. Undo in the first window
    # must preserve the newer write made by the second window.
    twice = ["type ceshi", "pick 测试", "pick 一下"]
    f.replay(*twice, "new", *twice, "use 0", "key 65288", "sync")
    check(counts(sync / "B/predict.userdb.txt")["A;测试", "一下"], 3)
    f.replay(*whole, "delete 0", "sync")
    cleared = counts(sync / "B/predict.userdb.txt")
    check(cleared["A;我想", "吃饭"], -2)
    schema = f.shared / "predict_demo.schema.yaml"
    text = schema.read_text(encoding="utf8")
    schema.write_text(text.replace("reset: 2", "reset: 1"), encoding="utf8")
    device(f, "C", root / "sync-reorder")
    rows = f.replay(*whole, *meal, "new", *split, "type chifan")
    check(rows[-2][2], [])
    check(rows[-1][2][:2], ["吃饭", "迟饭"])
    check(f.replay("type 4", "type jin")[-1][2][:2], ["斤", "金"])
    f.replay("type ceshi", "pick 测试", "type yixia", "pick 一下", "key 65288", "sync")
    undone = counts(root / "sync-reorder/C/predict.userdb.txt")
    if ("A;测试", "一下") in undone:
        raise AssertionError("immediate backspace did not undo the new record")
    # The ranking window must not truncate later pages, and a full set of
    # learned homophones must not acquire an eleventh ordinary candidate.
    chars = "甲乙丙丁戊己庚辛壬癸子丑寅卯辰巳午未申酉"
    homophones = [a + b for a in chars for b in chars][:60]
    with (f.shared / "predict_demo.dict.yaml").open("a", encoding="utf8") as fp:
        for rank, word in enumerate(homophones):
            fp.write(f"{word}\tyi xia\t{3000 - rank}\n")
    capacity = root / "sync-capacity"
    seed = capacity / "seed/predict.userdb.txt"
    seed.parent.mkdir(parents=True)
    seed.write_text("# Rime user dictionary\n#@/db_name\tpredict\n#@/db_type\tuserdb\n"
                    "#@/user_id\tseed\n" +
                    "".join(f"A;{prev}\t{w}\tc=1 d=0 t=0\n"
                            for prev in ("我想", "饭") for w in homophones[:10]),
                    encoding="utf8")
    device(f, "capacity", capacity)
    select_new = ["type yixia", "next", "next", "pick " + homophones[10]]
    f.replay("sync", *split, *select_new, "new", "type xiang", "pick 想",
             "type fan", "pick 饭", *select_new, "sync")
    saved = counts(capacity / "capacity/predict.userdb.txt")
    for prev in ("我想", "饭"):
        if ("A;" + prev, homophones[10]) in saved:
            raise AssertionError(f"learned an eleventh branch after {prev}")
    for prev in ("想", "想饭"):
        check(saved["A;" + prev, homophones[10]], 1)
    last_page = f.replay(*whole, "type yixia", *(["next"] * 10))[-1][2]
    if homophones[50] not in last_page:
        raise AssertionError(f"lost candidates after the ranking window: {last_page}")
    schema.write_text(text.replace("reset: 2", "reset: 0"), encoding="utf8")
    device(f, "D", root / "sync-off")
    check(f.replay(*whole, *meal, "new", *split)[-1][2], [])
    if (f.user / "predict.userdb").exists():
        raise AssertionError("disabled mode opened the database")
    context_learning(root / "contexts", args)
    punctuation = root / "punctuation"
    punctuation.mkdir()
    terminal_learning(punctuation, args)
    print("PASS user-predict: modes, word and sentence contexts, terminal punctuation, length limits, window isolation, sync, poetry, keys, classifiers, deletion, undo, capacity and paging")


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("package", choices=["rewrite", "user-predict"])
    p.add_argument("deployer", type=lambda arg: Path(arg).resolve())
    p.add_argument("replay", type=lambda arg: Path(arg).resolve())
    args = p.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        (rewrite if args.package == "rewrite" else predict)(Path(tmp), args)
