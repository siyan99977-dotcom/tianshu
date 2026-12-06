# 按键映射参考

## 配置文件

`/data/adb/tianshu/keys.conf`，每行一条：

```
<手势>:<按键> = <命令>
```

改完保存即热重载，无需重启守护。

## 手势

| 名称 | 触发条件 |
|---|---|
| `tap` | 单次按下后 320ms 内无后续按下 |
| `double` | 320ms 内连续两次 |
| `triple` | 320ms 内连续三次 |
| `hold` | 按住超过 600ms 且未构成组合 |
| `combo` | 两个不同按键在 260ms 内先后按下 |

## 按键名

`VOLUMEUP` `VOLUMEDOWN` `POWER` `HOME` `BACK` `MENU` `SEARCH` `CAMERA`
`MEDIA` `PLAYPAUSE` `NEXTSONG` `PREVSONG` `MUTE` `F1`–`F12`

也可以直接写 `KEY_` 前缀形式，如 `KEY_VOLUMEUP`。

## 常用命令

```sh
# 打开应用（不需要 Activity 名）
am start -a android.intent.action.MAIN -c android.intent.category.LAUNCHER -p com.example.app

# 系统按键
input keyevent 3      # 桌面
input keyevent 4      # 返回
input keyevent 187    # 最近任务
input keyevent 26     # 电源
input keyevent 85     # 播放/暂停
input keyevent 24     # 音量+

# 截图
screencap -p /sdcard/DCIM/Screenshots/$(date +%s).png

# 组合多条
input keyevent 3; sleep 0.2; input keyevent 187
```

## 注意事项

- 监听不拦截，系统原行为照常
- `VOLUMEUP+VOLUMEDOWN` 与系统截图快捷键冲突，会双触发
- `POWER` 长按会先弹关机菜单，建议只用双击/三击
- 命令以 root 身份执行，注意不要写会造成循环触发的命令
