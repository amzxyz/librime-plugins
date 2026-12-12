# librime-rewrite

在部署时编译制表符规则，在输入时按候选文字查询。可以追加派生候选、替换文字、显示注释，或按输入码提供简码候选。

## 最小用例

将本目录复制到带 [部署扩展接口](https://github.com/rime/librime/pull/1315) 的 librime 的 `plugins/rewrite/`，启用 `BUILD_MERGED_PLUGINS` 重新编译。试验时使用空的用户目录和本包的 [example](example/) 作为共享目录。

```sh
mkdir -p demo-user
build/bin/rime_deployer --build "$PWD/demo-user" "$PWD/plugins/rewrite/example"
```

在示例方案键入 `x`，候选依次是「微笑」「😊」。自己的方案只需把过滤器加进原有的列表，在同名配置段指定规则文件。

```yaml
engine:
  filters: [rewriter@emoji, uniquifier]
emoji:
  option: true
  mode: derive
  files: [data/emoji.txt]
```

`data/emoji.txt` 的每行是原文、一个制表符和目标。相同原文可分行给出多个值。空行及以 `#` 起始的注释会跳过。用户目录中的同名文件优先于共享目录；修改文件后重新部署。

## 模式

| `mode` | 命中后的效果 |
| --- | --- |
| `derive` | 原候选在前，依次追加派生结果 |
| `replace` | 替换候选文字 |
| `comment` | 保留候选文字，把目标写入注释 |
| `abbrev` | 按当前输入码插入匹配项，可用 `insert_position` 和 `insert_count` 调整 |

`option: true` 表示常开，也可以填写方案开关名，或多个开关名的列表。可用 `tags` 限定分段，`enable_sentence: true` 开启句内匹配。使用 `files` 时可设置 `key_xlit` 转写源键。多阶段转换可改用 `preset`，由共享目录的 `rewriter/presets.yaml` 指定阶段和文件。

## 部署行为

模块在初始化时调用 `SchemaDeploymentPlugin::Register`。宿主完成方案编译后，插件读取已应用补丁的过滤器列表，为引用的资源向 `CompileGraph` 添加任务，声明输出及内存估算。含 `name` 和 `when` 的条件过滤器也参与部署。

默认产物为 `build/<方案名>.<配置段>.rewrite.bin`。可通过 `resource` 指定多个实例共享的名字。同批次同名同内容只编译一次，同名且定义冲突会使部署失败。部署时读取源文件计算内容指纹，指纹一致会复用现有产物。新文件写好后才替换旧文件；规则解析失败时仍可使用之前成功编译的资源。运行时按需映射二进制文件，部署结束时刷新共享资源句柄。

源码来源与许可见 [NOTICE](NOTICE) 和 [LICENSE](LICENSE)。
