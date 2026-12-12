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
    check({k: v for k, v in dump.items() if k[1] == "吃饭"}, {("A;我想", "吃饭"): 1})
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
                    "".join(f"A;我想\t{w}\tc=1 d=0 t=0\n" for w in homophones[:10]),
                    encoding="utf8")
    device(f, "capacity", capacity)
    f.replay("sync", *whole, "type yixia", "next", "next", "pick " + homophones[10], "sync")
    if ("A;我想", homophones[10]) in counts(capacity / "capacity/predict.userdb.txt"):
        raise AssertionError("learned an eleventh branch in the same candidate group")
    last_page = f.replay(*whole, "type yixia", *(["next"] * 10))[-1][2]
    if homophones[50] not in last_page:
        raise AssertionError(f"lost candidates after the ranking window: {last_page}")
    schema.write_text(text.replace("reset: 2", "reset: 0"), encoding="utf8")
    device(f, "D", root / "sync-off")
    check(f.replay(*whole, *meal, "new", *split)[-1][2], [])
    if (f.user / "predict.userdb").exists():
        raise AssertionError("disabled mode opened the database")
    print("PASS user-predict: modes, learning, split/whole context, window isolation, sync, poetry, keys, classifiers, deletion, undo, capacity and paging")


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("package", choices=["rewrite", "user-predict"])
    p.add_argument("deployer", type=lambda arg: Path(arg).resolve())
    p.add_argument("replay", type=lambda arg: Path(arg).resolve())
    args = p.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        (rewrite if args.package == "rewrite" else predict)(Path(tmp), args)
