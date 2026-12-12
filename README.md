# librime-plugins

两个可单独编译的 Rime 原生插件。将需要的包目录复制到官方 librime 的 `plugins/`，在 librime 根目录构建。

| 包 | 写进方案的组件 | 内核要求 |
| --- | --- | --- |
| [rewrite](rewrite/) | `rewriter@名称` | 提供 `SchemaDeploymentPlugin` 的内核。当前可用官方部署提案 [rime/librime#1315](https://github.com/rime/librime/pull/1315) 试用 |
| [user-predict](user-predict/) | `user_predictor`、`user_predict_translator`、`user_predict_filter` | 官方 librime，已验证版本见下方回归说明 |

## 取用

在已有的 librime 源码根目录执行。以下示例只安装预测包。

```sh
git clone --depth 1 --filter=blob:none --sparse https://github.com/amzxyz/librime-plugins.git ../plugin-collection
git -C ../plugin-collection sparse-checkout set user-predict
cp -R ../plugin-collection/user-predict plugins/
cmake -S . -B build -DBUILD_MERGED_PLUGINS=ON
cmake --build build
```

试用复写时，在**独立的官方 librime 检出**中切换到部署提案，再添加复写包。

```sh
git fetch https://github.com/rime/librime.git refs/pull/1315/head
git switch --detach FETCH_HEAD
git -C ../plugin-collection sparse-checkout add rewrite
cp -R ../plugin-collection/rewrite plugins/
cmake -S . -B build -DBUILD_MERGED_PLUGINS=ON
cmake --build build
```

合并编译会将组件装入 librime。自定义前端若显式指定模块列表，可加入 `rewrite` 或 `user_predict`。使用固定插件白名单的打包脚本还需包含相应目录。两个包各有可独立部署的最小方案，见 [复写示例](rewrite/example/) 和 [预测示例](user-predict/example/)。

## 回归

Linux 回归使用官方 `rime_deployer --build` 编译方案，然后通过 Rime 前端 C API 逐键输入、点选、切换会话并同步用户数据。预测基线为 [官方 940d92c](https://github.com/rime/librime/commit/940d92c2ae9311928c9fcce9ea0e110f00ba2557)，复写的部署基线为 [#1315 的 a841fff](https://github.com/rime/librime/pull/1315/commits/a841fffc13b3ca4bc99a94622b261fcbe85542ff)。复现命令见 [测试说明](tests/README.md)。

每个包内附许可证和来源记录。
