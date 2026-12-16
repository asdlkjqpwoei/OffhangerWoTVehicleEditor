#include "EditorWindow.h"
#include <shellapi.h>
#include <winrt/Microsoft.UI.Xaml.XamlTypeInfo.h>
#include <winrt/Windows.UI.Xaml.Interop.h>

// The CMake dependency scanner can run NuGet's common initializer target twice.
// Use the SDK's generated registration helper explicitly, exactly once.
namespace Microsoft::Windows::Foundation::UndockedRegFreeWinRT::AutoInitialize
{
	void Initialize();
}

namespace
{
	struct EditorApp : Xaml::ApplicationT<EditorApp, Xaml::Markup::IXamlMetadataProvider>
	{
			std::shared_ptr<EditorWindow> MainWindow;
			Settings Preferences;
			Xaml::XamlTypeInfo::XamlControlsXamlMetaDataProvider Metadata;

			explicit EditorApp(Settings Input) : Preferences(std::move(Input)) {}

			void OnLaunched(Xaml::LaunchActivatedEventArgs const&)
			{
				try
				{
					Resources().MergedDictionaries().Append(Controls::XamlControlsResources());
					MainWindow = std::make_shared<EditorWindow>(Preferences);
					MainWindow->Initialize();
				}
				catch (winrt::hresult_error const& Error)
				{
					std::wstring Message = L"Startup failed (" +
						std::to_wstring(uint32_t(Error.code().value)) + L"):\n" +
						std::wstring(Error.message());
					MessageBoxW(
						nullptr, Message.c_str(), L"OffHanger WoT Offline Vehicle Editor", MB_ICONERROR);
					Exit();
				}
				catch (std::exception const& Error)
				{
					MessageBoxW(nullptr,
						TextUtils::Wide(Error.what()).c_str(),
						L"OffHanger WoT Offline Vehicle Editor",
						MB_ICONERROR);
					Exit();
				}
			}

			// Programmatic WinUI applications must supply the type provider that the
			// XAML compiler normally generates for an App.xaml project.
			Xaml::Markup::IXamlType GetXamlType(winrt::Windows::UI::Xaml::Interop::TypeName const& Type)
			{
				return Metadata.GetXamlType(Type);
			}

			Xaml::Markup::IXamlType GetXamlType(winrt::hstring const& Name)
			{
				return Metadata.GetXamlType(Name);
			}

			winrt::com_array<Xaml::Markup::XmlnsDefinition> GetXmlnsDefinitions()
			{
				return Metadata.GetXmlnsDefinitions();
			}
	};

	void StartEditor(Settings const& Preferences, Xaml::ApplicationInitializationCallbackParams const&)
	{
		winrt::make<EditorApp>(Preferences);
	}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
	try
	{
		Microsoft::Windows::Foundation::UndockedRegFreeWinRT::AutoInitialize::Initialize();
		winrt::init_apartment(winrt::apartment_type::single_threaded);
		Settings Preferences;
		Preferences.Load();
		Xaml::Application::Start(std::bind_front(StartEditor, Preferences));
		return 0;
	}
	catch (winrt::hresult_error const& Error)
	{
		MessageBoxW(nullptr, Error.message().c_str(), L"OffHanger WoT Offline Vehicle Editor", MB_ICONERROR);
		return 1;
	}
	catch (std::exception const& Error)
	{
		MessageBoxW(nullptr,
			TextUtils::Wide(Error.what()).c_str(),
			L"OffHanger WoT Offline Vehicle Editor",
			MB_ICONERROR);
		return 1;
	}
}
