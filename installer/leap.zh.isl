; ============================================================
;  leap 思维导图 —— 安装向导文案覆盖层
;  与 ChineseSimplified.isl 一起加载（后者在前，本文件在后覆盖）。
;  目的：
;    1. 去掉所有 (&X) 加速键标记 —— 安装向导界面不显示 "(&N)" 这类字样；
;    2. 把 7 个步骤页的标题/副标题/说明改成产品文案。
;  文件必须 UTF-8 编码。
; ============================================================

[CustomMessages]
; 任务分组标题 / 任务项文案（这三个属于 CustomMessages，不是 Messages）
AdditionalIcons=附加快捷方式：
CreateDesktopIcon=创建桌面快捷方式
AssociateTask=关联 .leap 思维导图文件

[Messages]
; ---------- 按钮 ----------
ButtonBack=< 上一步
ButtonNext=下一步 >
ButtonInstall=安装
ButtonFinish=完成
ButtonCancel=取消
ButtonOK=确定
ButtonYes=是
ButtonNo=否
ButtonYesToAll=全部是
ButtonNoToAll=全部否
ButtonBrowse=浏览...
ButtonWizardBrowse=浏览...
ButtonNewFolder=新建文件夹

; ---------- 1 欢迎 ----------
WelcomeLabel1=欢迎使用 [name] 安装向导
WelcomeLabel2=即将在您的计算机上安装 [name/ver]。

; ---------- 2 许可协议 ----------
WizardLicense=许可协议
LicenseLabel3=GNU 通用公共许可证 第 3 版 · 2007 年 6 月 29 日。请阅读以下条款，继续安装即表示接受。
LicenseAccepted=我同意此协议
LicenseNotAccepted=我不同意此协议

; ---------- 3 目标位置 ----------
WizardSelectDir=选择目标位置
SelectDirDesc=您想将 [name] 安装在哪里？
SelectDirLabel3=安装程序会将 [name] 安装到下面的文件夹中。
SelectDirBrowseLabel=点击“下一步”继续。如需安装到其他位置，点击“浏览”选择。
DiskSpaceMBLabel=至少需要 [mb] MB 的可用磁盘空间。

; ---------- 4 附加任务 ----------
WizardSelectTasks=选择附加任务
SelectTasksDesc=安装程序会在安装 [name] 时执行以下任务。
SelectTasksLabel2=选择您希望安装程序在安装 [name] 时执行的附加任务。

; ---------- 5 准备安装 ----------
WizardReady=准备安装
ReadyLabel1=安装程序已准备好，点击“安装”开始。
ReadyLabel2a=点击“安装”后请勿关闭窗口，过程约需 1 分钟。
ReadyLabel2b=点击“安装”后请勿关闭窗口，过程约需 1 分钟。

; ---------- 6 正在安装 ----------
WizardInstalling=正在安装
InstallingLabel=安装程序正在安装 [name]，请稍候。

; ---------- 7 完成 ----------
FinishedHeadingLabel=完成 [name] 安装向导
FinishedLabel=安装程序已在您的计算机中安装了 [name]。
FinishedLabelNoIcons=安装程序已在您的计算机中安装了 [name]。
ClickFinish=点击“完成”退出安装程序。

; ---------- 其他常见对话框 ----------
RunEntryExec=运行 %1
WizardPreparing=正在准备安装
PreparingDesc=安装程序正在准备安装 [name]，请稍候。
