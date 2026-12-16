#pragma once
#include <windows.h>
#undef GetCurrentTime
#include "Crew.h"
#include "SaveSession.h"
#include "VehicleWorkspace.h"
#include "VehicleParameters.h"
#include <microsoft.ui.xaml.window.h>
#include <winrt/Microsoft.UI.Dispatching.h>
#include <winrt/Microsoft.UI.Windowing.h>
#include <winrt/Microsoft.UI.Xaml.Automation.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.Controls.Primitives.h>
#include <winrt/Microsoft.UI.Xaml.h>
#include <winrt/Microsoft.UI.Xaml.Input.h>
#include <winrt/Microsoft.UI.Xaml.Markup.h>
#include <winrt/Microsoft.UI.Xaml.Media.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.UI.Text.h>
#include <chrono>
#include <array>

namespace Xaml = winrt::Microsoft::UI::Xaml;
namespace Controls = winrt::Microsoft::UI::Xaml::Controls;
using winrt::Windows::Foundation::IAsyncAction;
using winrt::Windows::Foundation::IAsyncOperation;
using winrt::Windows::Foundation::IInspectable;

struct Settings
{
		FileSystem::path DataFolder;
		FileSystem::path GameFolder;
		FileSystem::path OverrideFolder;
		FileSystem::path LastSave;
		FileSystem::path CacheFolder;
		bool Chinese = true;
		bool ProfileUi = false;
		int Theme = 0;
		uint32_t Accent = 0xff5e9eff;

		void Load();
		void Save() const;
};

class UiPerformance
{
		struct Entry
		{
				std::string Name, Detail;
				double Milliseconds{};
				uint64_t PrivateBytes{};
		};

		std::vector<Entry> Entries;
		std::vector<winrt::weak_ref<Controls::Control>> RetiredControls;

		bool Enabled{};

	public:
		inline bool IsEnabled() const { return Enabled; }

		inline void SetEnabled(bool Value) { Enabled = Value; }

		class Scope
		{
				UiPerformance* Owner{};
				std::string Name, Detail;
				std::chrono::steady_clock::time_point Started;

			public:
				Scope& operator=(Scope const&) = delete;

				Scope(UiPerformance& Trace, std::string Name, std::string Detail);

				Scope(Scope const&) = delete;

				~Scope();
		};

		void Flush(FileSystem::path const& Target) const noexcept;
		Scope Measure(std::string Name, std::string Detail = {});
		void WatchRetired(Controls::Control const& Control);
};

struct VehicleFilterControls
{
		Controls::TextBox Search{nullptr};
		Controls::ComboBox Nation{nullptr}, Tier{nullptr}, Class{nullptr}, Kind{nullptr}, Sort{nullptr};

		static Controls::Grid Build(bool Chinese,
			VehicleFilterControls& Filters,
			std::function<void()> Changed,
			bool Sidebar = false);
		static VehicleFilter Read(VehicleFilterControls const& Filters);
};

class UiFiles final
{
	public:
		UiFiles() = delete;

		static FileSystem::path ApplicationFolder();
		static FileSystem::path DefaultSavePath();
		static FileSystem::path SavePathInFolder(FileSystem::path const& Folder);

		static HWND NativeWindow(Xaml::Window const& Window);
		static FileSystem::path PickFile(Xaml::Window const& Window,
			bool Save,
			wchar_t const* FilterName,
			wchar_t const* Pattern,
			wchar_t const* DefaultName = L"",
			bool Folder = false);
};

class UiLayout final
{
	public:
		UiLayout() = delete;

		static void ArrangeGridColumns(Controls::Grid const& Grid, int Columns);
		static Xaml::GridLength Auto();
		static Controls::Grid Columns(std::initializer_list<Xaml::GridLength> Widths);
		static Xaml::GridLength Pixels(double Size);
		static Controls::Grid Rows(std::initializer_list<Xaml::GridLength> Heights);
		static Xaml::GridLength Star(double Weight = 1);

		static Controls::ComboBox Combo(std::vector<winrt::hstring> const& Items, int Selected = 0);
		static Controls::TextBlock Label(winrt::hstring const& Text, double Size = 14);
		static Controls::ScrollViewer Scroll(Xaml::UIElement const& Content);
		static Controls::StackPanel Stack(bool Horizontal = false, double Spacing = 8);

		static Controls::ListViewItem ListRow(winrt::hstring const& Text);
		static void SetListRows(Controls::ListView const& List, std::vector<winrt::hstring> const& Rows);
};

class UiText final
{
	public:
		UiText() = delete;

		static winrt::hstring Translate(bool Chinese, char const* Key);

		static winrt::hstring HString(std::string const& Utf8);
		static std::string String(winrt::hstring const& Text);

		static int64_t NonnegativeInteger(winrt::hstring const& Text);
};
