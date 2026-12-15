# WinUI 2.8 XAML Islands Lab

一个用于验证 **传统 Win32 HWND + 系统内置旧版 XAML Islands + WinUI 2.8** 的独立 C++/WinRT 示例工程。项目可作为后续桌面应用集成 XAML Islands 与复用 Classic 主题资源的起点。

> 这是技术验证工程。README 描述了工程配置和代码预期；请在目标 Visual Studio/Windows 环境中自行编译与运行确认。

## 功能

- 使用 Win32 窗口作为宿主，以 `Windows.UI.Xaml.Hosting.DesktopWindowXamlSource` 承载 XAML Island。
- 使用 C++/WinRT 和 NuGet 引入 WinUI 2.8，不依赖 WinUI 3、Windows App SDK 或新版 XAML Islands。
- 同一套控件实例和布局支持三种启动风格，设置后重启生效：
  - **Modern**：WinUI 2.8 `ControlsResourcesVersion::Version2`（默认）。
  - **Legacy**：WinUI 2.8 `ControlsResourcesVersion::Version1`。
  - **Classic**：以 Version1 资源为基础，并加载 `Themes/Classic/Classic.xaml` 中提取自 Windows 10 SDK 14393 的早期 UWP 控件资源，另含 MenuFlyout 与 AutoSuggestBox 模板及浅色、深色和高对比度资源。
- 提供 Button、TextBox、ComboBox、CheckBox、RadioButton、Slider、ToggleSwitch、ProgressBar 和 NavigationView 等控件示例。
- 支持 Per-Monitor V2 DPI 感知，并在 DPI 改变时同步调整 XAML Island。
- 记忆窗口尺寸（DIP）及最大化状态。
- 提供浅色/深色主题切换（立即应用并保存）和系统默认/中文/英文语言选项（重启生效）；均为通用演示设置。
- 支持 MSIX Desktop Bridge Full Trust 打包；窗口使用 Win32 自绘标题栏，保留系统窗口缩放边框、最小化/最大化/关闭、悬停按下状态和 DPI 适配。

## 工具链与依赖

工程文件当前指定：

- Visual Studio 2026，C++ 桌面开发和 MSIX Packaging 工具。
- MSVC v143（工程使用 `<PlatformToolset>v143</PlatformToolset>`）。
- Windows SDK `10.0.26100.0`；最低目标版本 `10.0.18362.0`（Windows 10 1903）。
- NuGet 包：
  - `Microsoft.Windows.CppWinRT` `3.0.260818.1`
  - `Microsoft.UI.Xaml` `2.8.7`
  - `Microsoft.Toolkit.Win32.UI.SDK` `6.1.2`
- 打包项目声明 Microsoft.UI.Xaml 2.8 Framework Package 依赖。目标机器需安装匹配架构的 WinUI 2.8 Framework Package，或按其官方分发方式提供依赖。

解决方案配置包含 **Win32（x86）、x64、ARM64** 的 Debug 和 Release。各架构的 NuGet 资产和目标机运行条件应分别确认。Windows 10 1903 是清单声明的最低版本；具体功能及框架包在该系统上的可用性仍受系统更新和依赖部署情况影响。

## 打开与运行

1. 使用 Visual Studio 打开 `WinUI28-XamlIslands-Lab.sln`。
2. 还原解决方案中的 NuGet 包（尤其是 C++ 项目的 `Microsoft.Windows.CppWinRT`、`Microsoft.UI.Xaml` 和 Toolkit 包），并确认安装了 v143 工具集、Windows SDK 10.0.26100.0 和 Desktop Bridge/MSIX 工具。工程会从 NuGet 生成的 `$(MSBuildProjectFile).nuget.g.props/targets` 导入 C++/WinRT 与 WinUI 构建配置。
3. 选择目标架构（Win32、x64 或 ARM64）和配置。
4. 通过 `WinUI28IslandLab.Package` 打包项目生成并部署 MSIX。未签名配置适用于本机开发调试；向他人分发时应配置可信签名，并确保所需 WinUI 2.8 Framework Package 可用。
5. 启动应用后在“应用风格”中选择风格。切换保存后需重启；应用内提供立即重启入口。

不同 Visual Studio 安装可能将 MSIX 工具或打包菜单命名略有不同。首次打开时如出现 SDK/工具集缺失提示，应在 Visual Studio Installer 中安装相应组件，不要把工程工具集改为未安装的版本。

## 目录

- `main.cpp`：Win32 宿主、XAML Islands 生命周期、XAML 控件和风格设置。
- `WinUI28IslandLab.vcxproj`：C++/WinRT 应用工程及 NuGet 引用。
- `WinUI28IslandLab.Package.wapproj`：MSIX/Desktop Bridge 打包工程。
- `Package.appxmanifest`：Windows.Desktop、Full Trust 与框架依赖声明。
- `Themes/Classic/`：独立 Classic 资源字典及来源/适配记录。
- `Assets/`：默认白色及高对比度浅色版黑色 Windows 标志图、Win32 多尺寸图标，以及 MSIX 磁贴资源；默认使用白色；高对比度浅色背景下切换为黑色；导航图标随应用主题反向切换（浅色主题用黑图标，深色主题用白图标）；页面底色和导航栏/标题栏采用分层且同步的主题色。

## Classic 资源来源与再分发

Classic 字典记录在 `Themes/Classic/SOURCE.md` 中，基于本机 Windows SDK 14393 中的 UWP XAML 默认资源提取并为 WinUI 2.8 运行时做了必要适配。使用、修改或再分发这些资源前，请核查对应 Windows SDK / Windows 软件许可条款以及仓库发布时适用的许可要求。此示例不应被理解为 Microsoft 对自定义主题资源的支持或背书。

## 状态与限制

用户此前已报告当前模板工程可成功生成。本次同步未执行编译、打包、部署或启动；新增 DPI、窗口状态、主题和语言行为，以及所有架构和目标系统仍需在相应环境中自行实机验证。