#include <windows.h>
#include <windowsx.h>
#include <oleacc.h>
#include <shellapi.h>
#include <appmodel.h>
#include <shobjidl.h>
#include <objbase.h>
#include <knownfolders.h>
#include <shlobj.h>
#include <winreg.h>
#include "resource.h"
#include <windows.ui.xaml.hosting.desktopwindowxamlsource.h>

#include <string>
#include <algorithm>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.ApplicationModel.Activation.h>
#include <winrt/Windows.UI.h>
#include <winrt/Windows.UI.Popups.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Controls.Primitives.h>
#include <winrt/Windows.UI.Xaml.Hosting.h>
#include <winrt/Windows.UI.Xaml.Markup.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.XamlTypeInfo.h>
#include <winrt/base.h>

using namespace winrt;
using namespace Windows::UI::Xaml;
using namespace Windows::UI::Xaml::Controls;
using namespace Windows::UI::Xaml::Hosting;
namespace muxc = winrt::Microsoft::UI::Xaml::Controls;

namespace
{
    enum class AppStyle : DWORD
    {
        Legacy = 0,
        Modern = 1,
        Classic = 2,
    };

    constexpr wchar_t WindowClass[] = L"WinUI28IslandLabWindow";
    constexpr wchar_t SettingsKey[] = L"Software\\WinUI28IslandLab";
    constexpr wchar_t StyleValue[] = L"ControlsResourcesVersion";
    constexpr wchar_t ThemeValue[] = L"ThemePreference";
    constexpr wchar_t LanguageValue[] = L"LanguagePreference";
    constexpr wchar_t WindowWidthValue[] = L"WindowWidthDip";
    constexpr wchar_t WindowHeightValue[] = L"WindowHeightDip";
    constexpr wchar_t WindowMaximizedValue[] = L"WindowMaximized";
    constexpr int DefaultDpi = 96;
    constexpr int CaptionHeightDip = 32;
    constexpr int CaptionButtonWidthDip = 46;
    enum class CaptionButton : int { None = -1, Minimize = 0, Maximize = 1, Close = 2 };
    constexpr int CaptionButtonCount = 3;
    enum class ThemePreference : DWORD { Light = 0, Dark = 1 };
    enum class LanguagePreference : DWORD { System = 0, Chinese = 1, English = 2 };
    struct WindowSettings { LONG widthDip{ 1050 }; LONG heightDip{ 780 }; bool maximized{}; };

    HWND g_window{};
    BYTE g_navigationChannel{ 247 };
    bool g_darkTheme{};
    bool g_windowActive{ true };
    CaptionButton g_hoveredCaptionButton{ CaptionButton::None };
    CaptionButton g_pressedCaptionButton{ CaptionButton::None };
    RECT g_captionButtonRects[CaptionButtonCount]{};
    HWND g_islandWindow{};
    DesktopWindowXamlSource g_source{ nullptr };
    WindowsXamlManager g_xamlManager{ nullptr };
    Application g_application{ nullptr };
    muxc::XamlControlsResources g_controlResources{ nullptr };
    com_ptr<IDesktopWindowXamlSourceNative2> g_sourceNative2;
    Windows::UI::Xaml::Markup::IXamlMetadataProvider g_metadataProvider{ nullptr };
    AppStyle g_savedStyle{ AppStyle::Modern };
    bool g_restarting{};
    ThemePreference g_theme{ ThemePreference::Light };
    LanguagePreference g_language{ LanguagePreference::System };
    bool g_useEnglish{};
    bool g_highContrast{};
    bool g_iconSpecial{};
    BitmapIcon g_navigationIcon{ nullptr };
    WindowSettings g_windowSettings{};
    bool IsPackaged();
    bool IsLightSystemColor(COLORREF color)
    {
        const unsigned brightness = 299u * GetRValue(color) + 587u * GetGValue(color) + 114u * GetBValue(color);
        return brightness >= 128000u;
    }
    bool IsHighContrastEnabled()
    {
        HIGHCONTRASTW settings{ sizeof(settings) };
        return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(settings), &settings, 0) &&
            (settings.dwFlags & HCF_HIGHCONTRASTON) != 0;
    }

    bool NavigationIconUsesBlack()
    {
        return g_highContrast
            ? IsLightSystemColor(GetSysColor(COLOR_WINDOW))
            : !g_darkTheme;
    }

    void UpdateAppearanceIcons()
    {
        g_iconSpecial = g_highContrast && IsLightSystemColor(GetSysColor(COLOR_WINDOW));
        if (g_navigationIcon)
            g_navigationIcon.UriSource(Windows::Foundation::Uri(NavigationIconUsesBlack() ? L"ms-appx:///Assets/WindowsLogo.Special.png" : L"ms-appx:///Assets/WindowsLogo.Default.png"));
        if (g_window)
        {
            HICON icon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(g_iconSpecial ? IDI_APP_ICON_SPECIAL : IDI_APP_ICON));
            if (icon) { SendMessageW(g_window, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(icon)); SendMessageW(g_window, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon)); }
        }
    }
    hstring UiText(wchar_t const* chinese, wchar_t const* english) { return hstring(g_useEnglish ? english : chinese); }

    std::wstring GetLocalStateFile(wchar_t const* name)
    {
        UINT32 length{};
        if (GetCurrentPackageFamilyName(&length, nullptr) != ERROR_INSUFFICIENT_BUFFER || !length) return {};
        std::wstring family(length, L'\0');
        if (FAILED(GetCurrentPackageFamilyName(&length, family.data()))) return {};
        family.resize(length - 1);
        PWSTR local{};
        if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &local))) return {};
        std::wstring path = local; CoTaskMemFree(local);
        return path + L"\\Packages\\" + family + L"\\LocalState\\" + name;
    }
    bool ReadRegistryDword(wchar_t const* name, DWORD& value)
    {
        HKEY key{}; if (RegOpenKeyExW(HKEY_CURRENT_USER, SettingsKey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) return false;
        DWORD size=sizeof(value), type{}; auto result=RegQueryValueExW(key,name,nullptr,&type,reinterpret_cast<BYTE*>(&value),&size); RegCloseKey(key);
        return result==ERROR_SUCCESS && type==REG_DWORD && size==sizeof(value);
    }
    void WriteRegistryDword(wchar_t const* name, DWORD value)
    {
        HKEY key{}; if(RegCreateKeyExW(HKEY_CURRENT_USER,SettingsKey,0,nullptr,0,KEY_SET_VALUE,nullptr,&key,nullptr)==ERROR_SUCCESS)
        { RegSetValueExW(key,name,0,REG_DWORD,reinterpret_cast<const BYTE*>(&value),sizeof(value)); RegCloseKey(key); }
    }
    DWORD ReadPreference(wchar_t const* name, wchar_t const* filename, DWORD fallback)
    {
        if (!IsPackaged()) { DWORD value=fallback; ReadRegistryDword(name,value); return value; }
        auto path=GetLocalStateFile(filename); HANDLE file=path.empty()?INVALID_HANDLE_VALUE:CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file==INVALID_HANDLE_VALUE)return fallback; wchar_t digit{}; DWORD count{}; ReadFile(file,&digit,sizeof(digit),&count,nullptr); CloseHandle(file);
        return count==sizeof(digit)&&digit>=L'0'&&digit<=L'9'?static_cast<DWORD>(digit-L'0'):fallback;
    }
    void SavePreference(wchar_t const* name, wchar_t const* filename, DWORD value)
    {
        if(!IsPackaged()){WriteRegistryDword(name,value);return;} auto path=GetLocalStateFile(filename); if(path.empty())return;
        auto slash=path.find_last_of(L'\\'); if(slash!=std::wstring::npos)CreateDirectoryW(path.substr(0,slash).c_str(),nullptr);
        HANDLE file=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file!=INVALID_HANDLE_VALUE){wchar_t digit=static_cast<wchar_t>(L'0'+value);DWORD count{};WriteFile(file,&digit,sizeof(digit),&count,nullptr);CloseHandle(file);}
    }
    WindowSettings ReadWindowSettings()
    {
        WindowSettings value{};
        if (IsPackaged())
        {
            auto path = GetLocalStateFile(L"window.bin");
            HANDLE file = path.empty() ? INVALID_HANDLE_VALUE : CreateFileW(path.c_str(), GENERIC_READ,
                FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file != INVALID_HANDLE_VALUE)
            {
                DWORD data[3]{}, bytesRead{};
                ReadFile(file, data, sizeof(data), &bytesRead, nullptr);
                CloseHandle(file);
                if (bytesRead == sizeof(data))
                {
                    value.widthDip = static_cast<LONG>(data[0]);
                    value.heightDip = static_cast<LONG>(data[1]);
                    value.maximized = data[2] != 0;
                }
            }
        }
        else
        {
            DWORD data{};
            if (ReadRegistryDword(WindowWidthValue, data)) value.widthDip = static_cast<LONG>(data);
            if (ReadRegistryDword(WindowHeightValue, data)) value.heightDip = static_cast<LONG>(data);
            if (ReadRegistryDword(WindowMaximizedValue, data)) value.maximized = data != 0;
        }
        value.widthDip = (std::clamp)(value.widthDip, 640L, 7680L);
        value.heightDip = (std::clamp)(value.heightDip, 480L, 4320L);
        return value;
    }

    void SaveWindowSettings(HWND hwnd)
    {
        if (!hwnd || IsIconic(hwnd)) return;
        const bool maximized = IsZoomed(hwnd) != FALSE;
        RECT rect{};
        if (!maximized && !GetWindowRect(hwnd, &rect)) return;
        UINT dpi = GetDpiForWindow(hwnd);
        const DWORD width = maximized ? static_cast<DWORD>(g_windowSettings.widthDip) :
            static_cast<DWORD>(MulDiv(rect.right - rect.left, 96, dpi ? dpi : 96));
        const DWORD height = maximized ? static_cast<DWORD>(g_windowSettings.heightDip) :
            static_cast<DWORD>(MulDiv(rect.bottom - rect.top, 96, dpi ? dpi : 96));
        g_windowSettings = { static_cast<LONG>(width), static_cast<LONG>(height), maximized };
        if (IsPackaged())
        {
            const auto path = GetLocalStateFile(L"window.bin");
            if (path.empty()) return;
            const auto separator = path.find_last_of(L'\\');
            if (separator != std::wstring::npos) CreateDirectoryW(path.substr(0, separator).c_str(), nullptr);
            HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file != INVALID_HANDLE_VALUE)
            {
                DWORD data[3]{ width, height, maximized ? 1u : 0u }, bytesWritten{};
                WriteFile(file, data, sizeof(data), &bytesWritten, nullptr);
                CloseHandle(file);
            }
        }
        else
        {
            WriteRegistryDword(WindowWidthValue, width);
            WriteRegistryDword(WindowHeightValue, height);
            WriteRegistryDword(WindowMaximizedValue, maximized ? 1u : 0u);
        }
    }

    struct IslandApplication : ApplicationT<IslandApplication, Windows::UI::Xaml::Markup::IXamlMetadataProvider>
    {
        IslandApplication() = default;
        Windows::UI::Xaml::Markup::IXamlType GetXamlType(Windows::UI::Xaml::Interop::TypeName const& type)
        {
            return Microsoft::UI::Xaml::XamlTypeInfo::XamlControlsXamlMetaDataProvider().GetXamlType(type);
        }
        Windows::UI::Xaml::Markup::IXamlType GetXamlType(hstring const& name)
        {
            return Microsoft::UI::Xaml::XamlTypeInfo::XamlControlsXamlMetaDataProvider().GetXamlType(name);
        }
        com_array<Windows::UI::Xaml::Markup::XmlnsDefinition> GetXmlnsDefinitions()
        {
            return Microsoft::UI::Xaml::XamlTypeInfo::XamlControlsXamlMetaDataProvider().GetXmlnsDefinitions();
        }
        void OnActivated(Windows::ApplicationModel::Activation::IActivatedEventArgs const&) {}
        void OnLaunched(Windows::ApplicationModel::Activation::LaunchActivatedEventArgs const&) {}
        void OnFileActivated(Windows::ApplicationModel::Activation::FileActivatedEventArgs const&) {}
        void OnSearchActivated(Windows::ApplicationModel::Activation::SearchActivatedEventArgs const&) {}
        void OnShareTargetActivated(Windows::ApplicationModel::Activation::ShareTargetActivatedEventArgs const&) {}
        void OnFileOpenPickerActivated(Windows::ApplicationModel::Activation::FileOpenPickerActivatedEventArgs const&) {}
        void OnFileSavePickerActivated(Windows::ApplicationModel::Activation::FileSavePickerActivatedEventArgs const&) {}
        void OnCachedFileUpdaterActivated(Windows::ApplicationModel::Activation::CachedFileUpdaterActivatedEventArgs const&) {}
        void OnWindowCreated(Windows::UI::Xaml::WindowCreatedEventArgs const&) {}
        void OnBackgroundActivated(Windows::ApplicationModel::Activation::BackgroundActivatedEventArgs const&) {}
    };

    bool IsPackaged()
    {
        UINT32 length{};
        return GetCurrentPackageFamilyName(&length, nullptr) == ERROR_INSUFFICIENT_BUFFER;
    }

    ResourceDictionary LoadClassicResources(HINSTANCE module)
    {
        auto resource = FindResourceW(module, MAKEINTRESOURCEW(IDR_CLASSIC_XAML), RT_RCDATA);
        if (!resource) throw_hresult(HRESULT_FROM_WIN32(GetLastError()));

        auto size = SizeofResource(module, resource);
        auto loaded = LoadResource(module, resource);
        auto bytes = loaded ? LockResource(loaded) : nullptr;
        if (!size || !bytes) throw_hresult(E_FAIL);

        auto utf8 = static_cast<const char*>(bytes);
        auto characterCount = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8,
            static_cast<int>(size), nullptr, 0);
        if (characterCount <= 0) throw_hresult(HRESULT_FROM_WIN32(GetLastError()));

        std::wstring markup(static_cast<size_t>(characterCount), L'\0');
        if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, static_cast<int>(size),
            markup.data(), characterCount) != characterCount)
            throw_hresult(HRESULT_FROM_WIN32(GetLastError()));

        return Windows::UI::Xaml::Markup::XamlReader::Load(hstring(markup)).as<ResourceDictionary>();
    }

    AppStyle ReadStyle()
    {
        if (IsPackaged())
        {
            UINT32 familyLength{};
            if (GetCurrentPackageFamilyName(&familyLength, nullptr) == ERROR_INSUFFICIENT_BUFFER && familyLength)
            {
                std::wstring family(familyLength, L'\0');
                if (SUCCEEDED(GetCurrentPackageFamilyName(&familyLength, family.data())))
                {
                    family.resize(familyLength - 1);
                    PWSTR localState{};
                    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &localState)))
                    {
                        std::wstring file = localState;
                        CoTaskMemFree(localState);
                        file += L"\\Packages\\";
                        file += family;
                        file += L"\\LocalState\\style.txt";
                        HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
                        if (h != INVALID_HANDLE_VALUE)
                        {
                            wchar_t value{};
                            DWORD read{};
                            ReadFile(h, &value, sizeof(value), &read, nullptr);
                            CloseHandle(h);
                            if (read == sizeof(value))
                            {
                                if (value == L'0') return AppStyle::Legacy;
                                if (value == L'2') return AppStyle::Classic;
                            }
                        }
                    }
                }
            }
            return AppStyle::Modern;
        }

        DWORD value = static_cast<DWORD>(AppStyle::Modern), size = sizeof(value);
        HKEY key{};
        if (RegOpenKeyExW(HKEY_CURRENT_USER, SettingsKey, 0, KEY_QUERY_VALUE, &key) == ERROR_SUCCESS)
        {
            RegQueryValueExW(key, StyleValue, nullptr, nullptr, reinterpret_cast<BYTE*>(&value), &size);
            RegCloseKey(key);
        }
        if (value == static_cast<DWORD>(AppStyle::Legacy)) return AppStyle::Legacy;
        if (value == static_cast<DWORD>(AppStyle::Classic)) return AppStyle::Classic;
        return AppStyle::Modern;
    }

    hstring CurrentAumid()
    {
        UINT32 length{};
        if (GetCurrentApplicationUserModelId(&length, nullptr) != ERROR_INSUFFICIENT_BUFFER || !length) return {};
        std::wstring value(length, L'\0');
        if (FAILED(GetCurrentApplicationUserModelId(&length, value.data()))) return {};
        value.resize(length - 1);
        return hstring(value);
    }

    std::wstring GetPackageLocalStateFile()
    {
        UINT32 familyLength{};
        if (GetCurrentPackageFamilyName(&familyLength, nullptr) != ERROR_INSUFFICIENT_BUFFER || !familyLength)
            return {};
        std::wstring family(familyLength, L'\0');
        if (FAILED(GetCurrentPackageFamilyName(&familyLength, family.data()))) return {};
        family.resize(familyLength - 1);

        PWSTR localState{};
        if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &localState))) return {};
        std::wstring file = localState;
        CoTaskMemFree(localState);
        file += L"\\Packages\\";
        file += family;
        file += L"\\LocalState\\style.txt";
        return file;
    }

    void SaveStyle(AppStyle style)
    {
        if (IsPackaged())
        {
            std::wstring file = GetLocalStateFile(L"style.txt");
            if (!file.empty())
            {
                auto separator = file.find_last_of(L'\\');
                auto directory = file.substr(0, separator);
                CreateDirectoryW(directory.c_str(), nullptr);
                HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (h != INVALID_HANDLE_VALUE)
                {
                    wchar_t value = static_cast<wchar_t>(L'0' + static_cast<DWORD>(style));
                    DWORD written{};
                    WriteFile(h, &value, sizeof(value), &written, nullptr);
                    CloseHandle(h);
                }
            }
            return;
        }
        HKEY key{};
        if (RegCreateKeyExW(HKEY_CURRENT_USER, SettingsKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) == ERROR_SUCCESS)
        {
            DWORD value = static_cast<DWORD>(style);
            RegSetValueExW(key, StyleValue, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));
            RegCloseKey(key);
        }
    }

    void RestartPackagedApp()
    {
        if (!IsPackaged())
        {
            wchar_t executable[MAX_PATH]{};
            GetModuleFileNameW(nullptr, executable, static_cast<DWORD>(std::size(executable)));
            SHELLEXECUTEINFOW info{ sizeof(info) };
            info.fMask = SEE_MASK_NOCLOSEPROCESS;
            info.lpFile = executable;
            info.nShow = SW_SHOWNORMAL;
            if (ShellExecuteExW(&info))
            {
                g_restarting = true;
                DestroyWindow(g_window);
            }
            return;
        }

        com_ptr<IApplicationActivationManager> manager;
        if (SUCCEEDED(CoCreateInstance(CLSID_ApplicationActivationManager, nullptr, CLSCTX_LOCAL_SERVER, __uuidof(IApplicationActivationManager), manager.put_void())))
        {
            auto appId = CurrentAumid();
            if (appId.empty()) return;
            DWORD pid{};
            if (SUCCEEDED(manager->ActivateApplication(appId.c_str(), nullptr, AO_NONE, &pid)))
            {
                g_restarting = true;
                DestroyWindow(g_window);
            }
        }
    }

    StackPanel MakePanel(double spacing = 8)
    {
        StackPanel panel;
        panel.Spacing(spacing);
        return panel;
    }

    void ApplyTheme(muxc::NavigationView const& root, Grid const& pageHost, ThemePreference preference)
    {
        const bool dark = preference == ThemePreference::Dark;
        root.RequestedTheme(dark ? ElementTheme::Dark : ElementTheme::Light);

        const BYTE pageChannel = dark ? (g_savedStyle == AppStyle::Classic ? 16 : 32) : 255;
        const BYTE navigationChannel = dark
            ? (g_savedStyle == AppStyle::Classic ? 0 : 43)
            : (g_savedStyle == AppStyle::Classic ? 240 : 247);
        g_navigationChannel = navigationChannel;
        g_darkTheme = dark;

        const Windows::UI::Color pageColor{ 255, pageChannel, pageChannel, pageChannel };
        const Windows::UI::Color navigationColor{ 255, navigationChannel, navigationChannel, navigationChannel };
        auto pageBackground = Windows::UI::Xaml::Media::SolidColorBrush(pageColor);
        auto navigationBackground = Windows::UI::Xaml::Media::SolidColorBrush(navigationColor);
        root.Background(navigationBackground);
        pageHost.Background(pageBackground);

        auto resources = root.Resources();
        resources.Insert(box_value(hstring(L"NavigationViewDefaultPaneBackground")), navigationBackground);
        resources.Insert(box_value(hstring(L"NavigationViewExpandedPaneBackground")), navigationBackground);
        resources.Insert(box_value(hstring(L"NavigationViewTopPaneBackground")), navigationBackground);
        resources.Insert(box_value(hstring(L"NavigationViewContentBackground")), pageBackground);

        UpdateAppearanceIcons();
        if (g_window) InvalidateRect(g_window, nullptr, FALSE);
    }
    winrt::fire_and_forget ShowCenteredDialogAsync(
        Windows::UI::Xaml::XamlRoot xamlRoot, hstring title, hstring message)
    {
        ContentDialog dialog;
        dialog.XamlRoot(xamlRoot);
        dialog.Title(box_value(title));
        dialog.Content(box_value(message));
        dialog.CloseButtonText(UiText(L"确定", L"OK"));
        co_await dialog.ShowAsync();
    }
    winrt::fire_and_forget ShowDialogPreviewAsync(Windows::UI::Xaml::XamlRoot xamlRoot)
    {
        ContentDialog dialog;
        dialog.XamlRoot(xamlRoot);
        dialog.Title(box_value(UiText(L"ContentDialog 预览", L"ContentDialog preview")));
        dialog.Content(box_value(UiText(L"这是内容对话框示例。", L"This is a content dialog example.")));
        dialog.PrimaryButtonText(UiText(L"确定", L"OK"));
        dialog.SecondaryButtonText(UiText(L"取消", L"Cancel"));
        if (g_savedStyle == AppStyle::Classic)
            dialog.Style(unbox_value<Style>(g_application.Resources().Lookup(box_value(L"ClassicContentDialogStyle"))));
        co_await dialog.ShowAsync();
    }

    void BuildInterface()
    {
        muxc::NavigationView root;
        root.PaneDisplayMode(muxc::NavigationViewPaneDisplayMode::Left);
        root.IsBackButtonVisible(muxc::NavigationViewBackButtonVisible::Collapsed);
        root.IsSettingsVisible(false);
        Grid pageHost;
        ApplyTheme(root, pageHost, g_theme);
        auto weakRoot = make_weak(root);

        auto navItem = muxc::NavigationViewItem();
        navItem.Content(box_value(UiText(L"控件预览",L"Control preview")));
        g_navigationIcon = BitmapIcon();
        g_navigationIcon.UriSource(Windows::Foundation::Uri(NavigationIconUsesBlack() ? L"ms-appx:///Assets/WindowsLogo.Special.png" : L"ms-appx:///Assets/WindowsLogo.Default.png"));
        g_navigationIcon.ShowAsMonochrome(false);
        navItem.Icon(g_navigationIcon);
        root.MenuItems().Append(navItem);

        ScrollViewer scroll;
        auto layout = MakePanel(18);
        layout.Margin(Thickness{ 24, 20, 24, 24 });

        auto heading = TextBlock();
        heading.Text(UiText(L"WinUI 2.8 样式验证",L"WinUI 2.8 Style Preview"));
        heading.FontSize(24);
        layout.Children().Append(heading);

        auto modeRow = MakePanel(8);
        modeRow.Orientation(Orientation::Horizontal);
        auto modeLabel = TextBlock();
        modeLabel.Text(UiText(L"应用风格",L"App style"));
        modeLabel.VerticalAlignment(VerticalAlignment::Center);
        modeRow.Children().Append(modeLabel);

        ComboBox mode;
        mode.Width(250);
        mode.Items().Append(box_value(UiText(L"Legacy（Windows 10）",L"Legacy (Windows 10)")));
        mode.Items().Append(box_value(UiText(L"Modern（Windows 11）",L"Modern (Windows 11)")));
        mode.Items().Append(box_value(UiText(L"Classic（Early UWP）",L"Classic (Early UWP)")));
        mode.SelectedIndex(static_cast<int>(g_savedStyle));
        mode.SelectionChanged([mode, weakRoot](auto const&, auto const&)
        {
            if (mode.SelectedIndex() >= 0)
            {
                SaveStyle(static_cast<AppStyle>(mode.SelectedIndex()));
                if (auto currentRoot = weakRoot.get()) ShowCenteredDialogAsync(currentRoot.XamlRoot(), UiText(L"需要重启",L"Restart required"), UiText(L"设置已保存。应用风格将在重启后生效。",L"Style saved. Restart the app to apply it."));
            }
        });
        modeRow.Children().Append(mode);

        Button restart;
        restart.Content(box_value(UiText(L"立即重启",L"Restart now")));
        restart.Click([](auto const&, auto const&) { RestartPackagedApp(); });
        modeRow.Children().Append(restart);
        layout.Children().Append(modeRow);
        auto themeRow=MakePanel(8);themeRow.Orientation(Orientation::Horizontal);auto themeLabel=TextBlock();themeLabel.Text(UiText(L"应用主题",L"App theme"));themeLabel.VerticalAlignment(VerticalAlignment::Center);themeRow.Children().Append(themeLabel);
        ComboBox themeSelector;themeSelector.Width(220);themeSelector.Items().Append(box_value(UiText(L"浅色",L"Light")));themeSelector.Items().Append(box_value(UiText(L"深色",L"Dark")));themeSelector.SelectedIndex(g_theme==ThemePreference::Dark?1:0);auto weakPageHost=make_weak(pageHost);
        themeSelector.SelectionChanged([themeSelector,weakRoot,weakPageHost](auto const&,auto const&){int i=themeSelector.SelectedIndex();if(i<0)return;g_theme=i==1?ThemePreference::Dark:ThemePreference::Light;SavePreference(ThemeValue,L"theme.txt",static_cast<DWORD>(g_theme));if(auto r=weakRoot.get()){if(auto p=weakPageHost.get())ApplyTheme(r,p,g_theme);}});themeRow.Children().Append(themeSelector);layout.Children().Append(themeRow);
        auto languageRow=MakePanel(8);languageRow.Orientation(Orientation::Horizontal);auto languageLabel=TextBlock();languageLabel.Text(UiText(L"应用语言（重启生效）",L"App language (restart required)"));languageLabel.VerticalAlignment(VerticalAlignment::Center);languageRow.Children().Append(languageLabel);
        ComboBox languageSelector;languageSelector.Width(220);languageSelector.Items().Append(box_value(UiText(L"系统默认",L"System default")));languageSelector.Items().Append(box_value(UiText(L"中文",L"Chinese")));languageSelector.Items().Append(box_value(L"English"));languageSelector.SelectedIndex(static_cast<int>(g_language));
        languageSelector.SelectionChanged([languageSelector,weakRoot](auto const&,auto const&){int i=languageSelector.SelectedIndex();if(i<0)return;g_language=static_cast<LanguagePreference>(i);SavePreference(LanguageValue,L"language.txt",static_cast<DWORD>(g_language));if(auto currentRoot=weakRoot.get())ShowCenteredDialogAsync(currentRoot.XamlRoot(),UiText(L"需要重启",L"Restart required"),UiText(L"语言设置已保存，重启应用后生效。",L"Language saved. Restart the app to apply it."));});languageRow.Children().Append(languageSelector);layout.Children().Append(languageRow);

        auto note = TextBlock();
        auto styleName = g_savedStyle == AppStyle::Modern ? (g_useEnglish ? L"Modern (Version2)" : L"Modern（Version2）") :
            g_savedStyle == AppStyle::Classic ? (g_useEnglish ? L"Classic (Version1, square resources)" : L"Classic（Version1，方角资源）") : (g_useEnglish ? L"Legacy (Version1)" : L"Legacy（Version1）");
        note.Text(UiText(L"当前进程：",L"Current process: ") + hstring(styleName));
        layout.Children().Append(note);

        auto grid = Grid();
        grid.ColumnDefinitions().Append(ColumnDefinition());
        grid.ColumnDefinitions().Append(ColumnDefinition());
        grid.ColumnDefinitions().GetAt(0).Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
        grid.ColumnDefinitions().GetAt(1).Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
        auto left = MakePanel(16);
        auto right = MakePanel(16);
        left.Margin(Thickness{ 0, 0, 24, 0 });
        right.Margin(Thickness{ 24, 0, 0, 0 });

        Button button;
        button.Content(box_value(UiText(L"Button",L"Button")));
        button.Click([weakRoot](auto const&, auto const&) { if (auto currentRoot = weakRoot.get()) ShowCenteredDialogAsync(currentRoot.XamlRoot(), L"WinUI 2.8", UiText(L"Button 点击事件正常。",L"Button click event works.")); });
        left.Children().Append(button);

        Button dialogPreview;
        dialogPreview.Content(box_value(UiText(L"显示 ContentDialog", L"Show ContentDialog")));
        dialogPreview.Click([weakRoot](auto const&, auto const&)
        {
            if (auto currentRoot = weakRoot.get()) ShowDialogPreviewAsync(currentRoot.XamlRoot());
        });
        left.Children().Append(dialogPreview);

        TextBox textBox;
        textBox.Header(box_value(UiText(L"TextBox",L"TextBox")));
        textBox.PlaceholderText(UiText(L"输入文本",L"Enter text"));
        left.Children().Append(textBox);

        ComboBox combo;
        combo.Header(box_value(UiText(L"ComboBox",L"ComboBox")));
        combo.Items().Append(box_value(UiText(L"选项一",L"Option one")));
        combo.Items().Append(box_value(UiText(L"选项二",L"Option two")));
        combo.Items().Append(box_value(UiText(L"选项三",L"Option three")));
        combo.SelectedIndex(0);
        left.Children().Append(combo);

        AutoSuggestBox search;
        search.Header(box_value(UiText(L"AutoSuggestBox", L"AutoSuggestBox")));
        search.PlaceholderText(UiText(L"输入或选择建议", L"Type or choose a suggestion"));
        search.QueryIcon(SymbolIcon(Symbol::Find));
        search.Items().Append(box_value(UiText(L"示例建议一", L"Example suggestion one")));
        search.Items().Append(box_value(UiText(L"示例建议二", L"Example suggestion two")));
        search.Items().Append(box_value(UiText(L"示例建议三", L"Example suggestion three")));
        left.Children().Append(search);

        Button menuButton;
        menuButton.Content(box_value(UiText(L"打开菜单", L"Open menu")));
        MenuFlyout menu;
        MenuFlyoutItem menuItem;
        menuItem.Text(UiText(L"菜单选项", L"Menu option"));
        menu.Items().Append(menuItem);
        ToggleMenuFlyoutItem toggleMenuItem;
        toggleMenuItem.Text(UiText(L"可切换选项", L"Toggle option"));
        menu.Items().Append(toggleMenuItem);
        menu.Items().Append(MenuFlyoutSeparator());
        MenuFlyoutSubItem subMenu;
        subMenu.Text(UiText(L"子菜单", L"Submenu"));
        MenuFlyoutItem subMenuItem;
        subMenuItem.Text(UiText(L"子菜单选项", L"Submenu option"));
        subMenu.Items().Append(subMenuItem);
        menu.Items().Append(subMenu);
        menuButton.Flyout(menu);
        left.Children().Append(menuButton);
        CheckBox check;
        check.Content(box_value(UiText(L"CheckBox",L"CheckBox")));
        left.Children().Append(check);

        RadioButton radio1;
        radio1.GroupName(L"demo");
        radio1.Content(box_value(UiText(L"RadioButton A",L"RadioButton A")));
        radio1.IsChecked(true);
        left.Children().Append(radio1);
        RadioButton radio2;
        radio2.GroupName(L"demo");
        radio2.Content(box_value(UiText(L"RadioButton B",L"RadioButton B")));
        left.Children().Append(radio2);

        Slider slider;
        slider.Header(box_value(UiText(L"Slider",L"Slider")));
        slider.Minimum(0);
        slider.Maximum(100);
        slider.Value(40);
        left.Children().Append(slider);

        ToggleSwitch toggle;
        toggle.Header(box_value(UiText(L"ToggleSwitch",L"ToggleSwitch")));
        toggle.OffContent(box_value(UiText(L"关闭",L"Off")));
        toggle.OnContent(box_value(UiText(L"打开",L"On")));
        right.Children().Append(toggle);

        ProgressBar progress;
        progress.Minimum(0);
        progress.Maximum(100);
        progress.Value(65);
        auto progressLabel = TextBlock();
        progressLabel.Text(UiText(L"ProgressBar",L"ProgressBar"));
        right.Children().Append(progressLabel);
        right.Children().Append(progress);

        auto separator = TextBlock();
        separator.Text(UiText(L"NavigationView 由外层导航栏展示",L"NavigationView is shown by the outer navigation pane"));
        right.Children().Append(separator);

        right.SetValue(Grid::ColumnProperty(), box_value(1));
        grid.Children().Append(left);
        grid.Children().Append(right);
        layout.Children().Append(grid);
        scroll.Content(layout);
        pageHost.Children().Append(scroll);
        root.Content(pageHost);
        g_source.Content(root);
    }

    int CaptionHeightPixels(HWND window);

    void ResizeIsland()
    {
        if (!g_window || !g_islandWindow) return;
        RECT rect{};
        GetClientRect(g_window, &rect);
        const LONG captionPixels = static_cast<LONG>(CaptionHeightPixels(g_window));
        const LONG contentTop = (std::max)(rect.top, captionPixels);
        SetWindowPos(g_islandWindow, nullptr, rect.left, contentTop,
                     (std::max)(0L, rect.right - rect.left),
                     (std::max)(0L, rect.bottom - contentTop),
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }

    UINT WindowDpi(HWND window)
    {
        const UINT dpi = GetDpiForWindow(window);
        return dpi ? dpi : DefaultDpi;
    }

    int CaptionHeightPixels(HWND window)
    {
        return MulDiv(CaptionHeightDip, static_cast<int>(WindowDpi(window)), DefaultDpi);
    }

    void UpdateCaptionButtonRects(HWND window)
    {
        RECT client{};
        GetClientRect(window, &client);
        const int buttonWidth = MulDiv(CaptionButtonWidthDip,
            static_cast<int>(WindowDpi(window)), DefaultDpi);
        const LONG right = client.right;
        const LONG top = client.top;
        const LONG bottom = (std::min)(client.bottom,
            static_cast<LONG>(CaptionHeightPixels(window)));
        for (int i = 0; i < CaptionButtonCount; ++i)
        {
            const int left = right - (CaptionButtonCount - i) * buttonWidth;
            g_captionButtonRects[i] = RECT{ left, top, left + buttonWidth, bottom };
        }
    }

    CaptionButton CaptionButtonAt(POINT point)
    {
        for (int i = 0; i < CaptionButtonCount; ++i)
            if (PtInRect(&g_captionButtonRects[i], point))
                return static_cast<CaptionButton>(i);
        return CaptionButton::None;
    }

    CaptionButton CaptionButtonFromHitTest(WPARAM hit)
    {
        if (hit == HTMINBUTTON) return CaptionButton::Minimize;
        if (hit == HTMAXBUTTON) return CaptionButton::Maximize;
        if (hit == HTCLOSE) return CaptionButton::Close;
        return CaptionButton::None;
    }

    LRESULT CaptionButtonHitTest(CaptionButton button)
    {
        switch (button)
        {
        case CaptionButton::Minimize: return HTMINBUTTON;
        case CaptionButton::Maximize: return HTMAXBUTTON;
        case CaptionButton::Close: return HTCLOSE;
        default: return HTCLIENT;
        }
    }

    BYTE BlendByte(BYTE base, BYTE overlay, int alpha)
    {
        return static_cast<BYTE>((base * (255 - alpha) + overlay * alpha + 127) / 255);
    }

    COLORREF BlendCaptionColor(COLORREF base, COLORREF overlay, int alpha)
    {
        return RGB(BlendByte(GetRValue(base), GetRValue(overlay), alpha),
            BlendByte(GetGValue(base), GetGValue(overlay), alpha),
            BlendByte(GetBValue(base), GetBValue(overlay), alpha));
    }

    void PaintCaption(HWND window, HDC dc)
    {
        UpdateCaptionButtonRects(window);
        RECT caption{};
        GetClientRect(window, &caption);
        caption.bottom = CaptionHeightPixels(window);
        const COLORREF baseColor = RGB(g_navigationChannel, g_navigationChannel, g_navigationChannel);
        {
            HBRUSH background = CreateSolidBrush(baseColor);
            if (background)
            {
                FillRect(dc, &caption, background);
                DeleteObject(background);
            }
        }

        const UINT dpi = WindowDpi(window);
        const int buttonWidth = MulDiv(CaptionButtonWidthDip, static_cast<int>(dpi), DefaultDpi);
        const bool active = g_windowActive;
        for (int i = 0; i < CaptionButtonCount; ++i)
        {
            const auto button = static_cast<CaptionButton>(i);
            const bool hovered = button == g_hoveredCaptionButton;
            const bool pressed = button == g_pressedCaptionButton;
            if (hovered || pressed)
            {
                COLORREF fill{};
                if (button == CaptionButton::Close)
                    fill = pressed ? RGB(216, 136, 143) : RGB(232, 17, 35); // Firefox close hover/active colors.
                else if (g_darkTheme)
                    fill = BlendCaptionColor(baseColor, RGB(255, 255, 255), pressed ? 77 : 51);
                else
                    fill = BlendCaptionColor(baseColor, RGB(0, 0, 0), pressed ? 51 : 26);
                HBRUSH buttonBrush = CreateSolidBrush(fill);
                if (buttonBrush)
                {
                    FillRect(dc, &g_captionButtonRects[i], buttonBrush);
                    DeleteObject(buttonBrush);
                }
            }

            const wchar_t* glyph = L"\xE921"; // ChromeMinimize
            if (button == CaptionButton::Maximize)
                glyph = IsZoomed(window) ? L"\xE923" : L"\xE922"; // ChromeRestore / ChromeMaximize
            else if (button == CaptionButton::Close)
                glyph = L"\xE8BB"; // ChromeClose

            const int iconPixels = MulDiv(10, static_cast<int>(dpi), DefaultDpi);
            const bool useClassicMaximizeGlyph =
                g_savedStyle == AppStyle::Classic && button == CaptionButton::Maximize;
            const wchar_t* preferredFont = useClassicMaximizeGlyph
                ? L"Segoe MDL2 Assets" : L"Segoe Fluent Icons";
            const wchar_t* fallbackFont = useClassicMaximizeGlyph
                ? L"Segoe Fluent Icons" : L"Segoe MDL2 Assets";
            HFONT iconFont = CreateFontW(-iconPixels, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                DEFAULT_PITCH | FF_DONTCARE, preferredFont);
            HGDIOBJ oldFont = iconFont ? SelectObject(dc, iconFont) : nullptr;
            wchar_t actualFont[LF_FACESIZE]{};
            if (iconFont && GetTextFaceW(dc, LF_FACESIZE, actualFont) > 0 &&
                _wcsicmp(actualFont, preferredFont) != 0)
            {
                SelectObject(dc, oldFont);
                DeleteObject(iconFont);
                iconFont = CreateFontW(-iconPixels, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                    DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                    DEFAULT_PITCH | FF_DONTCARE, fallbackFont);
                oldFont = iconFont ? SelectObject(dc, iconFont) : nullptr;
            }
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, button == CaptionButton::Close && (hovered || pressed)
                ? RGB(255, 255, 255)
                : (active ? (g_darkTheme ? RGB(245, 245, 245) : RGB(32, 32, 32))
                          : (g_darkTheme ? RGB(160, 160, 160) : RGB(100, 100, 100))));
            RECT iconRect = g_captionButtonRects[i];
            DrawTextW(dc, glyph, 1, &iconRect,
                DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
            if (oldFont) SelectObject(dc, oldFont);
            if (iconFont) DeleteObject(iconFont);
        }

        NONCLIENTMETRICSW metrics{ sizeof(metrics) };
        if (SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS,
            sizeof(metrics), &metrics, 0, dpi))
        {
            HFONT titleFont = CreateFontIndirectW(&metrics.lfCaptionFont);
            HGDIOBJ oldFont = titleFont ? SelectObject(dc, titleFont) : nullptr;
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, g_darkTheme ? RGB(255, 255, 255) : RGB(0, 0, 0));
            RECT title = caption;
            title.left = MulDiv(12, static_cast<int>(dpi), DefaultDpi);
            title.right -= CaptionButtonCount * buttonWidth + MulDiv(8, static_cast<int>(dpi), DefaultDpi);
            DrawTextW(dc, L"WinUI 2.8 XAML Islands Lab", -1, &title,
                DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
            if (oldFont) SelectObject(dc, oldFont);
            if (titleFont) DeleteObject(titleFont);
        }
    }

    void InvalidateCaption(HWND window)
    {
        RECT caption{};
        GetClientRect(window, &caption);
        caption.bottom = CaptionHeightPixels(window);
        InvalidateRect(window, &caption, FALSE);
    }

    void CompleteCaptionButtonClick(HWND window, POINT point)
    {
        const CaptionButton pressed = g_pressedCaptionButton;
        g_pressedCaptionButton = CaptionButton::None;
        g_hoveredCaptionButton = CaptionButtonAt(point);
        if (GetCapture() == window) ReleaseCapture();
        InvalidateCaption(window);
        if (pressed == CaptionButtonAt(point))
        {
            WPARAM command = 0;
            if (pressed == CaptionButton::Minimize) command = SC_MINIMIZE;
            else if (pressed == CaptionButton::Maximize)
                command = IsZoomed(window) ? SC_RESTORE : SC_MAXIMIZE;
            else if (pressed == CaptionButton::Close) command = SC_CLOSE;
            if (command) PostMessageW(window, WM_SYSCOMMAND, command, 0);
        }
    }
    LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
    {
        switch (message)
        {
        case WM_NCCALCSIZE:
        {
            RECT proposedWindowRect{};
            if (wParam)
                proposedWindowRect = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam)->rgrc[0];
            else
                proposedWindowRect = *reinterpret_cast<RECT*>(lParam);

            // Let USER32 calculate the non-client frame first. This preserves
            // the DPI-aware resize border, maximized work-area inset and DWM
            // frame geometry. Move only the standard caption band into client
            // space; the app then draws its fixed 32-DIP caption there.
            const LRESULT result = DefWindowProcW(window, message, wParam, lParam);
            RECT* clientRect = wParam
                ? &reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam)->rgrc[0]
                : reinterpret_cast<RECT*>(lParam);
            if (clientRect)
            {
                if (!IsZoomed(window))
                {
                    // In a restored window the default client top is below both
                    // the native caption and the complete top sizing frame
                    // (SM_CYSIZEFRAME plus SM_CXPADDEDBORDER). Align it with the
                    // proposed outer top so the custom 32-DIP caption starts
                    // immediately at the window frame. WM_NCHITTEST below keeps
                    // the resize hit zone overlapping this client area.
                    clientRect->top = proposedWindowRect.top;
                }
                else
                {
                    // Maximized geometry remains the existing USER32 work-area
                    // calculation with only the native caption band in client space.
                    const int nativeCaption = GetSystemMetricsForDpi(
                        SM_CYCAPTION, WindowDpi(window));
                    clientRect->top -= nativeCaption;
                }
            }
            return result;
        }
        case WM_NCHITTEST:
        {
            UpdateCaptionButtonRects(window);
            POINT point{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            const POINT screenPoint = point;
            ScreenToClient(window, &point);
            const CaptionButton button = CaptionButtonAt(point);
            if (button != CaptionButton::None)
                return CaptionButtonHitTest(button);

            // The restored-window client area now reaches the top outer edge.
            // Preserve native resizing by routing that overlapping edge strip
            // to the standard system sizing commands, using the full DPI-aware
            // sizing-frame metrics (visible frame plus padded resize border).
            if (!IsZoomed(window))
            {
                RECT outer{};
                if (GetWindowRect(window, &outer))
                {
                    const UINT dpi = WindowDpi(window);
                    const int frameX = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) +
                        GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                    const int frameY = GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi) +
                        GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                    if (screenPoint.y >= outer.top &&
                        screenPoint.y < outer.top + frameY)
                    {
                        if (screenPoint.x < outer.left + frameX)
                            return HTTOPLEFT;
                        if (screenPoint.x >= outer.right - frameX)
                            return HTTOPRIGHT;
                        return HTTOP;
                    }
                }
            }

            // Keep USER32's DPI-aware non-client resize and border hit tests;
            // only turn the remaining custom caption client area into HTCAPTION.
            const LRESULT nativeHit = DefWindowProcW(window, message, wParam, lParam);
            switch (nativeHit)
            {
            case HTLEFT: case HTRIGHT: case HTTOP: case HTBOTTOM:
            case HTTOPLEFT: case HTTOPRIGHT: case HTBOTTOMLEFT: case HTBOTTOMRIGHT:
                return nativeHit;
            case HTMINBUTTON: case HTMAXBUTTON: case HTCLOSE: case HTSYSMENU:
                // The app owns all caption controls; suppress any remaining
                // USER32 caption-button hit region outside our exact rectangles.
                return point.y >= 0 && point.y < CaptionHeightPixels(window)
                    ? HTCAPTION : HTCLIENT;
            }
            if (point.y >= 0 && point.y < CaptionHeightPixels(window))
                return HTCAPTION;
            return nativeHit;
        }
        case WM_GETTITLEBARINFOEX:
        {
            UpdateCaptionButtonRects(window);
            auto* info = reinterpret_cast<TITLEBARINFOEX*>(lParam);
            if (info)
            {
                RECT client{};
                GetClientRect(window, &client);
                RECT caption{ client.left, client.top, client.right, CaptionHeightPixels(window) };
                POINT origin{ caption.left, caption.top };
                ClientToScreen(window, &origin);
                OffsetRect(&caption, origin.x, origin.y);
                info->rcTitleBar = caption;
                info->rgrect[0] = caption;
                info->rgstate[0] = 0;
                for (int i = 1; i < CCHILDREN_TITLEBAR + 1; ++i)
                {
                    info->rgrect[i] = RECT{};
                    info->rgstate[i] = STATE_SYSTEM_INVISIBLE;
                }
                const int stateIndex[CaptionButtonCount]{ 2, 3, 5 };
                for (int i = 0; i < CaptionButtonCount; ++i)
                {
                    RECT buttonRect = g_captionButtonRects[i];
                    POINT buttonOrigin{ buttonRect.left, buttonRect.top };
                    ClientToScreen(window, &buttonOrigin);
                    OffsetRect(&buttonRect, buttonOrigin.x, buttonOrigin.y);
                    info->rgrect[stateIndex[i]] = buttonRect;
                    info->rgstate[stateIndex[i]] = STATE_SYSTEM_FOCUSABLE;
                }
            }
            return 0;
        }
        case WM_NCMOUSEMOVE:
        {
            const CaptionButton button = CaptionButtonFromHitTest(wParam);
            if (button != g_hoveredCaptionButton)
            {
                g_hoveredCaptionButton = button;
                InvalidateCaption(window);
            }
            TRACKMOUSEEVENT tracking{ sizeof(tracking), TME_LEAVE | TME_NONCLIENT, window, 0 };
            TrackMouseEvent(&tracking);
            return 0;
        }
        case WM_NCMOUSELEAVE:
        case WM_MOUSELEAVE:
            if (GetCapture() != window && g_hoveredCaptionButton != CaptionButton::None)
            {
                g_hoveredCaptionButton = CaptionButton::None;
                InvalidateCaption(window);
            }
            return 0;
        case WM_NCLBUTTONDOWN:
        {
            const CaptionButton button = CaptionButtonFromHitTest(wParam);
            if (button != CaptionButton::None)
            {
                g_pressedCaptionButton = button;
                g_hoveredCaptionButton = button;
                SetCapture(window);
                InvalidateCaption(window);
                return 0;
            }
            break;
        }
        case WM_NCLBUTTONUP:
        {
            if (g_pressedCaptionButton != CaptionButton::None)
            {
                POINT point{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
                ScreenToClient(window, &point);
                CompleteCaptionButtonClick(window, point);
                return 0;
            }
            break;
        }
        case WM_NCLBUTTONDBLCLK:
            if (CaptionButtonFromHitTest(wParam) != CaptionButton::None)
                return 0;
            break;
        case WM_MOUSEMOVE:
            if (GetCapture() == window && g_pressedCaptionButton != CaptionButton::None)
            {
                POINT point{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
                UpdateCaptionButtonRects(window);
                g_hoveredCaptionButton = CaptionButtonAt(point);
                InvalidateCaption(window);
                return 0;
            }
            break;
        case WM_LBUTTONUP:
            if (GetCapture() == window && g_pressedCaptionButton != CaptionButton::None)
            {
                POINT point{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
                UpdateCaptionButtonRects(window);
                CompleteCaptionButtonClick(window, point);
                return 0;
            }
            break;
        case WM_CAPTURECHANGED:
        case WM_CANCELMODE:
            if (g_pressedCaptionButton != CaptionButton::None)
            {
                g_pressedCaptionButton = CaptionButton::None;
                g_hoveredCaptionButton = CaptionButton::None;
                InvalidateCaption(window);
            }
            break;
        case WM_ERASEBKGND:
        {
            RECT caption{};
            GetClientRect(window, &caption);
            caption.bottom = CaptionHeightPixels(window);
            HBRUSH brush = CreateSolidBrush(RGB(
                g_navigationChannel, g_navigationChannel, g_navigationChannel));
            if (brush)
            {
                FillRect(reinterpret_cast<HDC>(wParam), &caption, brush);
                DeleteObject(brush);
            }
            return 1;
        }
        case WM_PAINT:
        {
            PAINTSTRUCT paint{};
            HDC dc = BeginPaint(window, &paint);
            PaintCaption(window, dc);
            EndPaint(window, &paint);
            return 0;
        }
        case WM_ACTIVATE:
            g_windowActive = LOWORD(wParam) != WA_INACTIVE;
            InvalidateCaption(window);
            break;
        case WM_THEMECHANGED:
            InvalidateCaption(window);
            ResizeIsland();
            break;
        case WM_SETTINGCHANGE:
            if (lParam && _wcsicmp(reinterpret_cast<wchar_t const*>(lParam), L"HighContrast") == 0)
            {
                g_highContrast = IsHighContrastEnabled();
                UpdateAppearanceIcons();
            }
            break;
        case WM_DPICHANGED:
        {
            const auto suggestedRect = reinterpret_cast<const RECT*>(lParam);
            if (suggestedRect)
            {
                SetWindowPos(window, nullptr, suggestedRect->left, suggestedRect->top,
                    suggestedRect->right - suggestedRect->left, suggestedRect->bottom - suggestedRect->top,
                    SWP_NOZORDER | SWP_NOACTIVATE);
            }
            ResizeIsland();
            return 0;
        }
        case WM_EXITSIZEMOVE:
            SaveWindowSettings(window);return 0;
        case WM_SIZE:
            ResizeIsland();
            InvalidateRect(window, nullptr, FALSE);
            return 0;
        case WM_SETFOCUS:
            if (g_islandWindow) SetFocus(g_islandWindow);
            return 0;
        case WM_DESTROY:
            SaveWindowSettings(window);
            if (g_restarting)
            {
                g_sourceNative2 = nullptr;
                if (g_source)
                {
                    g_source.Close();
                    g_source = nullptr;
                }
                g_controlResources = nullptr;
                g_application = nullptr;
                g_metadataProvider = nullptr;
                g_xamlManager = nullptr;
            }
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(window, message, wParam, lParam);
    }

    void ShutdownXaml()
    {
        g_sourceNative2 = nullptr;
        if (g_source)
        {
            g_source.Close();
            g_source = nullptr;
        }
        g_controlResources = nullptr;
        g_application = nullptr;
        g_metadataProvider = nullptr;
        g_xamlManager = nullptr;
        // WindowsXamlManager shutdown completes asynchronously; drain queued work first.
        MSG pending{};
        while (PeekMessageW(&pending, nullptr, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&pending);
            DispatchMessageW(&pending);
        }
    }
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand)
{
    try
    {
        winrt::init_apartment(winrt::apartment_type::single_threaded);
        g_savedStyle = ReadStyle();
        g_theme = ReadPreference(ThemeValue,L"theme.txt",0)==1?ThemePreference::Dark:ThemePreference::Light;
        g_darkTheme = g_theme == ThemePreference::Dark;
        g_navigationChannel = g_darkTheme ? 32 : 247;
        DWORD lang=ReadPreference(LanguageValue,L"language.txt",0);g_language=lang==1?LanguagePreference::Chinese:lang==2?LanguagePreference::English:LanguagePreference::System;
        g_useEnglish=g_language==LanguagePreference::English||(g_language==LanguagePreference::System&&PRIMARYLANGID(GetUserDefaultUILanguage())!=LANG_CHINESE);
        g_windowSettings=ReadWindowSettings();
        g_highContrast = IsHighContrastEnabled();
        g_iconSpecial = g_highContrast && IsLightSystemColor(GetSysColor(COLOR_WINDOW));

        WNDCLASSEXW wc{ sizeof(wc) };
        wc.hInstance = instance;
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = WindowProc;
        wc.lpszClassName = WindowClass;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(g_iconSpecial ? IDI_APP_ICON_SPECIAL : IDI_APP_ICON));
        wc.hIconSm = wc.hIcon;
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        RegisterClassExW(&wc);
        const UINT initialDpi=GetDpiForSystem(); const int initialWidth=MulDiv(g_windowSettings.widthDip,initialDpi?initialDpi:96,96); const int initialHeight=MulDiv(g_windowSettings.heightDip,initialDpi?initialDpi:96,96);
        g_window = CreateWindowExW(0, WindowClass, L"WinUI 2.8 XAML Islands Lab", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, initialWidth, initialHeight, nullptr, nullptr, instance, nullptr);
        if (!g_window) return 1;

        // WinUI 2 requires its metadata provider to be initialized before the
        // XAML Application or any WinUI resource dictionary is created.
        Microsoft::UI::Xaml::XamlTypeInfo::XamlControlsXamlMetaDataProvider::Initialize();
        auto islandApp = make_self<IslandApplication>();
        g_application = islandApp.as<Application>();
        g_metadataProvider = islandApp.as<Windows::UI::Xaml::Markup::IXamlMetadataProvider>();
        g_xamlManager = WindowsXamlManager::InitializeForCurrentThread();

        // Load the single WinUI resource dictionary before creating any controls.
        g_controlResources = muxc::XamlControlsResources();
        g_controlResources.ControlsResourcesVersion(g_savedStyle == AppStyle::Modern
            ? muxc::ControlsResourcesVersion::Version2
            : muxc::ControlsResourcesVersion::Version1);
        g_application.Resources().MergedDictionaries().Append(g_controlResources);

        // Add overrides to the Application.Resources primary dictionary after
        // XamlControlsResources is merged. Primary dictionary keys take
        // precedence over keys in merged dictionaries. This runs only for
        // Classic, so Legacy and Modern retain their original WinUI defaults.
        if (g_savedStyle == AppStyle::Classic)
        {
            const Windows::UI::Xaml::CornerRadius squareCorners{ 0, 0, 0, 0 };
            g_application.Resources().Insert(box_value(hstring(L"ControlCornerRadius")), box_value(squareCorners));
            g_application.Resources().Insert(box_value(hstring(L"OverlayCornerRadius")), box_value(squareCorners));

            // This extracted 14393 dictionary is embedded as RCDATA so the
            // original, reusable XAML file does not require package-content
            // or MSIX manifest changes.
            try
            {
                g_application.Resources().MergedDictionaries().Append(LoadClassicResources(instance));
            }
            catch (winrt::hresult_error const&)
            {
                // Keep the app usable with the Version1 square-corner base if
                // a copied 14393 template is rejected by the current runtime.
                MessageBoxW(g_window,
                    L"Early UWP templates could not be loaded. The application will continue with the Classic Version1 base style.",
                    L"Classic resources unavailable", MB_OK | MB_ICONWARNING);
            }
        }

        // Attach only after WinUI 2 resources and the XAML application are ready.
        g_source = DesktopWindowXamlSource();
        auto native = g_source.as<IDesktopWindowXamlSourceNative>();
        check_hresult(native->AttachToWindow(g_window));
        check_hresult(native->get_WindowHandle(&g_islandWindow));
        g_sourceNative2 = g_source.as<IDesktopWindowXamlSourceNative2>();
        ResizeIsland();

        BuildInterface();
        ShowWindow(g_window, g_windowSettings.maximized ? SW_SHOWMAXIMIZED : showCommand);
        UpdateWindow(g_window);

        MSG message{};
        while (GetMessageW(&message, nullptr, 0, 0) > 0)
        {
            BOOL processed{};
            if (g_sourceNative2)
                check_hresult(g_sourceNative2->PreTranslateMessage(&message, &processed));
            if (!processed)
            {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
        }
        ShutdownXaml();
        return static_cast<int>(message.wParam);
    }
    catch (winrt::hresult_error const& error)
    {
        MessageBoxW(nullptr, error.message().c_str(), L"WinUI 2.8 XAML Islands Lab", MB_OK | MB_ICONERROR);
        return 1;
    }
}
