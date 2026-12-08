尤里的复仇（ConcordRTS 引擎 macOS 原生版）

要求：Apple 芯片（M1 及以后）的 Mac，macOS 12 或更新版本。不需要安装任何其他软件。

使用方法
1. 解压 zip，把 “Yuri's Revenge.app” 拖到“应用程序”文件夹（也可以放在任何地方）。
2. 第一次打开：在 app 上点右键 →“打开”→ 再点“打开”。
   （这个 app 没有苹果开发者签名，直接双击会提示“无法验证开发者”。只需右键打开一次，以后双击即可。）
   如果提示“已损坏，无法打开”，打开“终端”执行下面这行后再打开：
       xattr -cr "/Applications/Yuri's Revenge.app"
3. 之后直接双击即可玩。

操作提示
- Mac 的 Command 键等同于 Windows 的 Ctrl 键（编队 Command+数字 等）。
- 游戏在普通窗口中运行，可拖动窗口。
- 过场视频（Bink）在 Mac 上不播放，会自动跳过。

存档与设置
- 保存在 ~/Library/Application Support/ConcordRTS-YR/ ，删除 app 不会丢失存档。
- 运行日志：~/Library/Application Support/ConcordRTS-YR/last-run.log ，出问题时可把它发给维护者。

说明
- 本包含有原版游戏数据，仅供拥有正版游戏的本人在自己的设备上使用，请勿公开传播。
- 引擎：ConcordRTS（GPLv3），https://github.com/AdrianLuo-X/ConcordRTS
