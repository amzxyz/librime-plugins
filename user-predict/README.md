# librime-user-predict

根据实际选词学习上下文。以「我想」和「吃饭」为例，先选「我想」，再在「迟饭」「吃饭」中选「吃饭」。下次选定「我想」后，弹出模式直接显示「吃饭」；调频模式在继续输入 `chifan` 时将「吃饭」提前。分开上屏「我」「想」也可用同一条记录。

## 接入方案

将本目录放入官方 librime 的 `plugins/user-predict/`，重新编译。以下补丁在既有方案中添加三个组件及互斥开关。若方案已经通过 Lua 使用同一套预测，先移除那三项 Lua 组件，沿用已有开关和用户库。

```yaml
patch:
  "engine/processors/@before 0": user_predictor
  "engine/translators/@before 0": user_predict_translator
  "engine/filters/@next": user_predict_filter
  "switches/@next":
    options: [user_predict_off, user_predict_reorder, user_predict_post]
    states: [关闭预测, 上下文调频, 弹出预测]
    reset: 0
```

[完整示例](example/predict_demo.schema.yaml) 默认开启弹出预测。三个模式共用一份学习库。弹出候选使用长度为零、带有 `placeholder` 和 `prediction` 标签的分段，原始输入字符串保持为空。

| 配置项（`user_predict/` 下） | 默认值 | 用途 |
| --- | --- | --- |
| `db_name` | `predict` | 用户库基名，对应 `predict.userdb` |
| `max_candidates` | 5 | 每次弹出最多几项 |
| `max_predictions` | 3 | 连续点选最多弹出几轮 |
| `context_timeout` | 5000 | 两次上屏可连成上下文的间隔，单位毫秒，0 表示不限 |
| `custom_classifiers` | 内置量词 | 单字字符串或列表，空列表可关闭数字后的量词优先 |
| `enable_fallback_reorder` | `false` | 退格后重输同码时交换前两项符合条件的词 |
| `mobile_space` | `true` | 手机弹出预测时按空格输入半角空格。未配置时也读取原方案的 `super_processor/enable_predict_space` |

电脑端弹出预测时可用空格和数字选词。手机可点选预测，数字交回方案。按退格可以收起弹出的菜单；在超时前紧接上屏的退格可以撤销本次学习。输入会话各自保存上文，打开同一用户库的窗口共享库和权重更新。

## 数据与同步

`A;` 记录之前一到两次连续上屏的文字和下一次选词。完整上文优先，短上文补位。在调频模式只调整覆盖完整输入、字数最少的同码词，保留其他候选的槽位。一次最多检查前 50 个候选，更后面的候选仍可正常翻页。

从普通候选学习新词时，若当前同码组已有 10 个正计数分支，就停止增加新分支。已学过的词排到组首后，再选组首会保留原计数。删除动态联想会写入负计数，随用户资料同步到其他设备。

`S;` 是用户维护的数据，优先于动态联想。既可写「上文 → 下一句」，也可只写整句。下面各列以真实制表符分隔。

```text
S;床前明月光	疑是地上霜	c=1 d=0 t=0
S;书山有路勤为径	-	c=1 d=0 t=0
```

第一行在「床前明月光」之后给出「疑是地上霜」。第二行只存一条，输入「书山有路」可补「勤为径」，整句打完即结束。单字只弹出显式配置的续接。点选静态条目保留用户填写的权重。

首次启用调频或弹出预测后，普通 Rime 用户资料同步会合并本机的 `predict.userdb`。手工导入可将[带表头的示例](example/predict.userdb.txt)放在 `<同步目录>/example-poetry/predict.userdb.txt`，执行一次「同步用户资料」。两个设备应使用相同的库名。

行为来源与许可见 [NOTICE](NOTICE) 和 [LICENSE](LICENSE)。
