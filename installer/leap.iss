; ============================================================
;  leap 思维导图 —— Inno Setup 安装脚本
;  用法：先运行根目录的 build_release.bat 生成 release\leap-v<版本>-win64\，
;        再用 ISCC.exe 编译本文件；build_release.bat 会自动调用。
;  说明：免管理员（PrivilegesRequired=lowest），默认装到
;        %LOCALAPPDATA%\Programs\leap，用户可改路径。
;  7 个向导页：欢迎 / 许可协议 / 目标位置 / 附加任务 / 准备安装 / 正在安装 / 完成
; ============================================================

#define AppName "leap 思维导图"
#define AppShortName "leap"
; 版本号由 build_release.bat 通过 ISCC /DAppVersion=<VERSION> 传入，
; 这里的默认值只是为了让本文件能单独打开而不报错。
#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#define AppPublisher "刘羽林"
#define AppURL "https://github.com/xi2mu2/leap"
#define AppExeName "leap.exe"
#define ProgId "Leap.MindMap"

[Setup]
AppId={{6F1C2B34-9A7E-4D52-B0C8-3E5A7D914F60}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppPublisher}
AppPublisherURL={#AppURL}
AppSupportURL={#AppURL}/issues
AppUpdatesURL={#AppURL}/releases
DefaultDirName={localappdata}\Programs\{#AppShortName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
DisableDirPage=no
; 6.7 起默认值为 yes（不显示欢迎页），这里显式打开，保持「7 步」
DisableWelcomePage=no
PrivilegesRequired=lowest
OutputDir=..\release
OutputBaseFilename=leap-{#AppVersion}-setup
SetupIconFile=..\leap.ico
UninstallDisplayIcon={app}\{#AppExeName}
UninstallDisplayName={#AppName} {#AppVersion}
Compression=lzma2/max
SolidCompression=yes
; modern + dynamic：白色内容区，并跟随 Windows 浅色/深色模式
WizardStyle=modern dynamic
; 大图仅在 classic 风格下显示；modern 风格使用右上角小图
WizardImageFile=assets\wizard-large.bmp
WizardSmallImageFile=assets\wizard-small.png
WizardImageStretch=yes
LicenseFile=..\LICENSE
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
CloseApplications=yes
RestartApplications=no
; .leap 文件关联（写 HKCU，无需管理员）
ChangesAssociations=yes
; 防止两个安装程序同时运行
SetupMutex={#AppShortName}-setup-mutex
; 不弹语言选择框（只有简体中文）
ShowLanguageDialog=no
VersionInfoVersion={#AppVersion}.0
VersionInfoCompany={#AppPublisher}
VersionInfoDescription={#AppName} 安装程序
VersionInfoProductName={#AppName}
VersionInfoProductVersion={#AppVersion}
VersionInfoCopyright=Copyright (C) {#AppPublisher}  |  GNU GPL v3.0

[Languages]
; ChineseSimplified.isl 打底，leap.zh.isl 覆盖（去加速键、改文案）
Name: "chinesesimplified"; MessagesFile: "ChineseSimplified.isl,leap.zh.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"
Name: "associate"; Description: "{cm:AssociateTask}"; GroupDescription: "{cm:AdditionalIcons}"

[Files]
Source: "..\release\leap-v{#AppVersion}-win64\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\{#AppExeName}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExeName}"; Tasks: desktopicon

[Registry]
; ---- .leap 扩展名 -> 本程序 ----
Root: HKA; Subkey: "Software\Classes\.leap"; ValueType: string; ValueName: ""; ValueData: "{#ProgId}"; Flags: uninsdeletevalue; Tasks: associate
Root: HKA; Subkey: "Software\Classes\{#ProgId}"; ValueType: string; ValueName: ""; ValueData: "leap 思维导图"; Flags: uninsdeletekey; Tasks: associate
Root: HKA; Subkey: "Software\Classes\{#ProgId}\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\{#AppExeName},0"; Tasks: associate
Root: HKA; Subkey: "Software\Classes\{#ProgId}\shell\open"; ValueType: string; ValueName: ""; ValueData: "打开"; Tasks: associate
Root: HKA; Subkey: "Software\Classes\{#ProgId}\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\{#AppExeName}"" ""%1"""; Tasks: associate
; ---- 让“打开方式”里也能看到 leap ----
Root: HKA; Subkey: "Software\Classes\Applications\{#AppExeName}\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\{#AppExeName}"" ""%1"""; Tasks: associate
Root: HKA; Subkey: "Software\Classes\Applications\{#AppExeName}\SupportedTypes"; ValueType: string; ValueName: ".leap"; ValueData: ""; Tasks: associate
Root: HKA; Subkey: "Software\Classes\Applications\{#AppExeName}"; ValueType: string; ValueName: "FriendlyAppName"; ValueData: "{#AppName}"; Tasks: associate

[Run]
Filename: "{app}\{#AppExeName}"; Description: "{cm:LaunchProgram,{#StringChange(AppName, '&', '&&')}}"; Flags: nowait postinstall skipifsilent

[Code]
{ ---------- 底部“第 N 步，共 7 步”计数 ---------- }
var
  StepLabel: TNewStaticText;

function StepText(PageID: Integer): String;
begin
  case PageID of
    { 欢迎页与完成页按效果图不显示计数 }
    wpLicense:      Result := '第 2 步，共 7 步';
    wpSelectDir:    Result := '第 3 步，共 7 步';
    wpSelectTasks:  Result := '第 4 步，共 7 步';
    wpReady:        Result := '第 5 步，共 7 步';
    wpPreparing:    Result := '第 6 步，共 7 步';
    wpInstalling:   Result := '第 6 步，共 7 步';
  else
    Result := '';
  end;
end;

procedure PositionStepLabel;
begin
  if StepLabel = nil then Exit;
  { 与底部按钮同一条基线，左对齐 }
  StepLabel.Top := WizardForm.NextButton.Top +
                   (WizardForm.NextButton.Height - StepLabel.Height) div 2;
end;

procedure InitializeWizard;
begin
  StepLabel := TNewStaticText.Create(WizardForm);
  with StepLabel do
  begin
    Parent := WizardForm;
    Left := ScaleX(26);
    AutoSize := True;
    Caption := '';
  end;
  PositionStepLabel;
end;

procedure CurPageChanged(CurPageID: Integer);
var
  Cap: String;
  RunTop, Avail: Integer;
begin
  if StepLabel <> nil then
  begin
    StepLabel.Caption := StepText(CurPageID);
    PositionStepLabel;
  end;

  { 完成页：替换默认的 FinishedLabel 文案 }
  if CurPageID = wpFinished then
  begin
    Cap := '安装程序已在你的计算机中安装 {#AppName}。' + #13#10 + #13#10 +
           '安装位置：' + ExpandConstant('{app}') + #13#10 +
           '版本：{#AppVersion}' + #13#10 +
           '如何更新：应用内「设置 → 更新 → 检查更新」' + #13#10 +
           '如何卸载：Windows 设置 → 应用 → {#AppName}';
    WizardForm.FinishedLabel.Caption := Cap;

    { 默认只给 3 行高度。文案扩到 6 行后，控件不会自己长高，
      「如何更新 / 如何卸载」两行会被下面的「运行」勾选框压住
      （截图里看起来像这两行压根没生成）。

      处理办法：让 FinishedLabel 按内容自适应高度，再把 RunList
      放到它正下方。注意不能像早先那样再「钳回页面内」——
      RunList 的控件高度是给多行准备的一大块（实测 423px），
      一钳就会把它推回文字区上方，勾选框反而整个被盖住。
      这里改成「只压缩 RunList 的可用高度」，让它从文字底边往下
      延伸并被页面裁掉，勾选项永远在最顶部那一行。 }
    WizardForm.FinishedLabel.AutoSize := True;
    if WizardForm.RunList <> nil then
    begin
      RunTop := WizardForm.FinishedLabel.Top +
                WizardForm.FinishedLabel.Height + ScaleY(8);
      Avail := WizardForm.FinishedPage.ClientHeight - RunTop;
      if Avail > ScaleY(20) then
      begin
        WizardForm.RunList.Top := RunTop;
        if WizardForm.RunList.Height > Avail then
          WizardForm.RunList.Height := Avail;
      end;
    end;
  end;
end;
