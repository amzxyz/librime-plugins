# 运行回归

需要 Python 3、C++17 编译器，以及包含待测插件的官方 librime 构建。以下 Linux 示例假定已在源码的 `build/` 目录构建共享库和 `rime_deployer`。在本集合根目录执行，把 `RIME` 指向该次构建使用的源码检出。

```sh
RIME=/path/to/librime
B="$RIME/build"
c++ -std=c++17 -I"$RIME/src" tests/replay.cc -L"$B/lib" -Wl,-rpath,"$B/lib" -lrime -o "$B/plugin-replay"
python3 tests/regression.py user-predict "$B/bin/rime_deployer" "$B/plugin-replay"
python3 tests/regression.py rewrite "$B/bin/rime_deployer" "$B/plugin-replay"
```

只装了一个插件时，运行对应的那一行。每轮回放各自创建临时用户目录、共享目录和同步目录。复写测试包含一次预期失败的部署，用来核对先前编译的资源仍可查询。
