#include <windows.h>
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

    HWND g_window{};
    HWND g_islandWindow{};
    DesktopWindowXamlSource g_source{ nullptr };
    WindowsXamlManager g_xamlManager{ nullptr };
    Application g_application{ nullptr };
    muxc::XamlControlsResources g_controlResources{ nullptr };
    com_ptr<IDesktopWindowXamlSourceNative2> g_sourceNative2;
    Windows::UI::Xaml::Markup::IXamlMetadataProvider g_metadataProvider{ nullptr };
    AppStyle g_savedStyle{ AppStyle::Modern };
    bool g_restarting{};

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
            std::wstring file = GetPackageLocalStateFile();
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

    void BuildInterface()
    {
        muxc::NavigationView root;
        root.PaneDisplayMode(muxc::NavigationViewPaneDisplayMode::Left);
        root.IsBackButtonVisible(muxc::NavigationViewBackButtonVisible::Collapsed);
        root.IsSettingsVisible(false);

        auto navItem = muxc::NavigationViewItem();
        navItem.Content(box_value(L"控件预览"));
        root.MenuItems().Append(navItem);

        ScrollViewer scroll;
        auto layout = MakePanel(18);
        layout.Margin(Thickness{ 24, 20, 24, 24 });

        auto heading = TextBlock();
        heading.Text(L"WinUI 2.8 样式验证");
        heading.FontSize(24);
        layout.Children().Append(heading);

        auto modeRow = MakePanel(8);
        modeRow.Orientation(Orientation::Horizontal);
        auto modeLabel = TextBlock();
        modeLabel.Text(L"应用风格");
        modeLabel.VerticalAlignment(VerticalAlignment::Center);
        modeRow.Children().Append(modeLabel);

        ComboBox mode;
        mode.Width(250);
        mode.Items().Append(box_value(L"Legacy（Windows 10）"));
        mode.Items().Append(box_value(L"Modern（Windows 11）"));
        mode.Items().Append(box_value(L"Classic（Early UWP）"));
        mode.SelectedIndex(static_cast<int>(g_savedStyle));
        mode.SelectionChanged([mode](auto const&, auto const&)
        {
            if (mode.SelectedIndex() >= 0)
            {
                SaveStyle(static_cast<AppStyle>(mode.SelectedIndex()));
                Windows::UI::Popups::MessageDialog(L"设置已保存。应用风格将在重启后生效。", L"需要重启").ShowAsync();
            }
        });
        modeRow.Children().Append(mode);

        Button restart;
        restart.Content(box_value(L"立即重启"));
        restart.Click([](auto const&, auto const&) { RestartPackagedApp(); });
        modeRow.Children().Append(restart);
        layout.Children().Append(modeRow);

        auto note = TextBlock();
        auto styleName = g_savedStyle == AppStyle::Modern ? L"Modern（Version2）" :
            g_savedStyle == AppStyle::Classic ? L"Classic（Version1，方角资源）" : L"Legacy（Version1）";
        note.Text(L"当前进程：" + hstring(styleName));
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
        button.Content(box_value(L"Button"));
        button.Click([](auto const&, auto const&) { Windows::UI::Popups::MessageDialog(L"Button 点击事件正常。", L"WinUI 2.8").ShowAsync(); });
        left.Children().Append(button);

        TextBox textBox;
        textBox.Header(box_value(L"TextBox"));
        textBox.PlaceholderText(L"输入文本");
        left.Children().Append(textBox);

        ComboBox combo;
        combo.Header(box_value(L"ComboBox"));
        combo.Items().Append(box_value(L"选项一"));
        combo.Items().Append(box_value(L"选项二"));
        combo.Items().Append(box_value(L"选项三"));
        combo.SelectedIndex(0);
        left.Children().Append(combo);

        CheckBox check;
        check.Content(box_value(L"CheckBox"));
        left.Children().Append(check);

        RadioButton radio1;
        radio1.GroupName(L"demo");
        radio1.Content(box_value(L"RadioButton A"));
        radio1.IsChecked(true);
        left.Children().Append(radio1);
        RadioButton radio2;
        radio2.GroupName(L"demo");
        radio2.Content(box_value(L"RadioButton B"));
        left.Children().Append(radio2);

        Slider slider;
        slider.Header(box_value(L"Slider"));
        slider.Minimum(0);
        slider.Maximum(100);
        slider.Value(40);
        left.Children().Append(slider);

        ToggleSwitch toggle;
        toggle.Header(box_value(L"ToggleSwitch"));
        toggle.OffContent(box_value(L"关闭"));
        toggle.OnContent(box_value(L"打开"));
        right.Children().Append(toggle);

        ProgressBar progress;
        progress.Minimum(0);
        progress.Maximum(100);
        progress.Value(65);
        auto progressLabel = TextBlock();
        progressLabel.Text(L"ProgressBar");
        right.Children().Append(progressLabel);
        right.Children().Append(progress);

        auto separator = TextBlock();
        separator.Text(L"NavigationView 由外层导航栏展示");
        right.Children().Append(separator);

        right.SetValue(Grid::ColumnProperty(), box_value(1));
        grid.Children().Append(left);
        grid.Children().Append(right);
        layout.Children().Append(grid);
        scroll.Content(layout);
        root.Content(scroll);
        g_source.Content(root);
    }

    void ResizeIsland()
    {
        if (!g_window || !g_islandWindow) return;
        RECT rect{};
        GetClientRect(g_window, &rect);
        SetWindowPos(g_islandWindow, nullptr, rect.left, rect.top,
                     rect.right - rect.left, rect.bottom - rect.top,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }

    LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
    {
        switch (message)
        {
        case WM_SIZE:
            ResizeIsland();
            return 0;
        case WM_SETFOCUS:
            if (g_islandWindow) SetFocus(g_islandWindow);
            return 0;
        case WM_DESTROY:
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

        WNDCLASSEXW wc{ sizeof(wc) };
        wc.hInstance = instance;
        wc.lpfnWndProc = WindowProc;
        wc.lpszClassName = WindowClass;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        RegisterClassExW(&wc);
        g_window = CreateWindowExW(0, WindowClass, L"WinUI 2.8 XAML Islands Lab", WS_OVERLAPPEDWINDOW,
            CW_USEDEFAULT, CW_USEDEFAULT, 1050, 780, nullptr, nullptr, instance, nullptr);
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
        ShowWindow(g_window, showCommand);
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
