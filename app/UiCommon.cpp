#include "UiCommon.h"
#include <shlobj.h>
#include <shobjidl.h>
#include <sstream>
#include <psapi.h>

using winrt::box_value;
using winrt::check_hresult;
using winrt::com_ptr;
using winrt::hstring;
using winrt::implements;
using winrt::make;
using winrt::make_weak;
using winrt::single_threaded_observable_vector;

static std::unordered_map<std::string, std::array<hstring, 2>> UiStrings;

namespace
{
	// Data items have reference identity even if their displayed text is equal.
	// ListView creates and recycles only the containers near the viewport.
	struct ListText : implements<ListText, winrt::Windows::Foundation::IStringable>
	{
		hstring Text;

		explicit ListText(hstring Value) : Text(std::move(Value)) {}

		hstring ToString() const { return Text; }
	};
} // namespace

static Controls::Grid AddFilterChoices(Controls::Grid const& Page,
									   std::initializer_list<Controls::ComboBox> Items, int Row)
{
	Controls::Grid Choices = UiLayout::Columns({});
	Choices.RowSpacing(10);
	for (Controls::ComboBox const& Item : Items)
	{
		Choices.Children().Append(Item);
	}

	UiLayout::ArrangeGridColumns(Choices, int(Items.size()));
	Controls::Grid::SetRow(Choices, Row);
	Page.Children().Append(Choices);
	return Choices;
}

static bool IsControlAlive(winrt::weak_ref<Controls::Control> const& Weak)
{
	return bool(Weak.get());
}

static void ResizeFilterChoices(IInspectable const& Sender, Xaml::SizeChangedEventArgs const& Event)
{
	UiLayout::ArrangeGridColumns(Sender.as<Controls::Grid>(), Event.NewSize().Width >= 760 ? 5 : 3);
}

static void UpdateListContainer(Controls::ListViewBase const&,
								Controls::ContainerContentChangingEventArgs const& Event)
{
	if (Event.InRecycleQueue())
	{
		return;
	}

	winrt::Windows::Foundation::IStringable Item =
		Event.Item().try_as<winrt::Windows::Foundation::IStringable>();
	if (!Item)
	{
		return;
	}

	hstring Text = Item.ToString();
	Controls::Primitives::SelectorItem Container = Event.ItemContainer();
	Container.ContentTemplateRoot().as<Controls::TextBlock>().Text(Text);
	Xaml::Automation::AutomationProperties::SetName(Container, Text);
	Event.Handled(true);
}

FileSystem::path UiFiles::ApplicationFolder()
{
	wchar_t Buffer[32768];
	DWORD Length = GetModuleFileNameW(nullptr, Buffer, DWORD(std::size(Buffer)));
	if (!Length || Length >= std::size(Buffer))
	{
		throw std::runtime_error("Cannot locate the application folder");
	}

	return FileSystem::path(std::wstring(Buffer, Length)).parent_path();
}

FileSystem::path UiFiles::DefaultSavePath()
{
	PWSTR Folder{};
	check_hresult(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &Folder));
	FileSystem::path Result = FileSystem::path(Folder) / L"Wargaming.net/WorldOfTanks/offhangar2/account.dat";
	CoTaskMemFree(Folder);
	return Result;
}

FileSystem::path UiFiles::SavePathInFolder(FileSystem::path const& Folder)
{
	for (wchar_t const* Name : {L"account.dat", L"garage_state.json"})
	{
		if (FileSystem::is_regular_file(Folder / Name))
		{
			return Folder / Name;
		}

	}

	throw std::runtime_error("The selected folder contains neither account.dat nor garage_state.json");
}

HWND UiFiles::NativeWindow(Xaml::Window const& Window)
{
	HWND Handle{};
	check_hresult(Window.as<IWindowNative>()->get_WindowHandle(&Handle));
	return Handle;
}

FileSystem::path UiFiles::PickFile(Xaml::Window const& Window, bool Save, wchar_t const* FilterName,
								   wchar_t const* Pattern, wchar_t const* DefaultName, bool Folder)
{
	com_ptr<IFileDialog> Dialog;

	if (Save)
	{
		check_hresult(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER,
									   IID_PPV_ARGS(Dialog.put())));
	}
	else
	{
		check_hresult(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
									   IID_PPV_ARGS(Dialog.put())));
	}

	DWORD Options{};
	Dialog->GetOptions(&Options);
	Dialog->SetOptions(Options | FOS_FORCEFILESYSTEM | (Folder ? FOS_PICKFOLDERS : 0));

	if (!Folder)
	{
		COMDLG_FILTERSPEC Filters[] = {{FilterName, Pattern}, {L"All files", L"*.*"}};
		Dialog->SetFileTypes(2, Filters);

		if (DefaultName && *DefaultName)
		{
			FileSystem::path Initial(DefaultName);

			if (Initial.has_parent_path() && FileSystem::is_directory(Initial.parent_path()))
			{
				com_ptr<IShellItem> InitialFolder;
				check_hresult(SHCreateItemFromParsingName(Initial.parent_path().c_str(), nullptr,
														  IID_PPV_ARGS(InitialFolder.put())));
				check_hresult(Dialog->SetDefaultFolder(InitialFolder.get()));
			}

			check_hresult(Dialog->SetFileName(Initial.filename().c_str()));
		}

	}

	HRESULT Result = Dialog->Show(UiFiles::NativeWindow(Window));
	if (Result == HRESULT_FROM_WIN32(ERROR_CANCELLED))
	{
		return {};
	}

	check_hresult(Result);
	com_ptr<IShellItem> Item;
	check_hresult(Dialog->GetResult(Item.put()));
	PWSTR Name{};
	check_hresult(Item->GetDisplayName(SIGDN_FILESYSPATH, &Name));
	FileSystem::path Path(Name);
	CoTaskMemFree(Name);

	return Path;
}

void Settings::Load()
{
	DataFolder = UiFiles::ApplicationFolder();
	CacheFolder = DataFolder / L"Cache";
	UiStrings.clear();

	for (YAML::detail::iterator_value Entry : YamlFile::Read(DataFolder / L"Config/ui.yaml")["strings"])
	{
		UiStrings.emplace(Entry.first.as<std::string>(),
						  std::array<hstring, 2>{UiText::HString(Entry.second["zh"].as<std::string>()),
												 UiText::HString(Entry.second["en"].as<std::string>())});
	}

	Chinese = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_CHINESE;
	FileSystem::path Path = DataFolder / L"settings.yaml";
	if (!FileSystem::is_regular_file(Path))
	{
		return;
	}

	YAML::Node Data = YamlFile::Read(Path);
	Chinese = Data["language"].as<std::string>(Chinese ? "zh-CN" : "en-US") == "zh-CN";
	Theme = std::clamp(Data["theme"].as<int>(0), 0, 2);
	ProfileUi = Data["profile_ui"].as<bool>(false);
	Accent = Data["accent"].as<uint32_t>(Accent);
	GameFolder = TextUtils::Wide(Data["game"].as<std::string>(""));
	LastSave = TextUtils::Wide(Data["last_save"].as<std::string>(""));
}

void Settings::Save() const
{
	GameProcess::EnsureWritesAllowed();
	YAML::Node Data;
	Data["schema"] = 2;
	Data["language"] = Chinese ? "zh-CN" : "en-US";
	Data["theme"] = Theme;
	Data["accent"] = Accent;
	Data["game"] = FileIO::PathUtf8(GameFolder);
	Data["last_save"] = FileIO::PathUtf8(LastSave);
	if (ProfileUi)
	{
		Data["profile_ui"] = true;
	}

	YamlFile::Write(DataFolder / L"settings.yaml", Data);
}

UiPerformance::Scope::Scope(UiPerformance& Trace, std::string InputName, std::string InputDetail)
	: Owner(Trace.IsEnabled() ? &Trace : nullptr), Name(std::move(InputName)), Detail(std::move(InputDetail))
{
	if (Owner)
	{
		Started = std::chrono::steady_clock::now();
	}
}

UiPerformance::Scope::~Scope()
{
	if (!Owner)
	{
		return;
	}

	double Elapsed =
		std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - Started).count();
	PROCESS_MEMORY_COUNTERS_EX Memory{};
	K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&Memory),
							sizeof(Memory));

	try
	{
		if (Owner->Entries.size() < 4096)
		{
			Owner->Entries.push_back({std::move(Name), std::move(Detail), Elapsed, Memory.PrivateUsage});
		}

	}
	catch (...)
	{
	}
}

void UiPerformance::Flush(FileSystem::path const& Target) const noexcept
{
	if (!Enabled || Entries.empty() || GameProcess::IsRunning())
	{
		return;
	}

	try
	{
		YAML::Node Report;
		Report["format"] = "OffHanger.UiPerformance";
		Report["schema"] = 1;
		Report["retired_controls"] = RetiredControls.size();
		Report["retired_controls_alive"] =
			std::count_if(RetiredControls.begin(), RetiredControls.end(), IsControlAlive);

		for (UiPerformance::Entry const& Entry : Entries)
		{
			YAML::Node Item;
			Item["name"] = Entry.Name;
			Item["detail"] = Entry.Detail;
			Item["milliseconds"] = Entry.Milliseconds;
			Item["private_bytes"] = Entry.PrivateBytes;
			Report["samples"].push_back(Item);
		}

		YamlFile::Write(Target, Report);
	}
	catch (...)
	{
	}
}

UiPerformance::Scope UiPerformance::Measure(std::string Name, std::string Detail)
{
	return Scope(*this, std::move(Name), std::move(Detail));
}

void UiPerformance::WatchRetired(Controls::Control const& Control)
{
	if (Enabled && RetiredControls.size() < 4096)
	{
		RetiredControls.push_back(make_weak(Control));
	}
}

hstring UiText::Translate(bool Chinese, char const* Key)
{
	decltype(UiStrings)::iterator Item = UiStrings.find(Key);
	if (Item == UiStrings.end())
	{
		throw std::runtime_error(std::string("Missing UI YAML key: ") + Key);
	}

	return Item->second[Chinese ? 0 : 1];
}

hstring UiText::HString(std::string const& Utf8)
{
	return hstring(TextUtils::Wide(Utf8));
}

std::string UiText::String(hstring const& Text)
{
	return TextUtils::Utf8(Text.c_str());
}

int64_t UiText::NonnegativeInteger(hstring const& Text)
{
	std::string Value = TextUtils::Trim(UiText::String(Text));
	size_t End{};
	long long Result = std::stoll(Value, &End);
	if (End != Value.size() || Result < 0)
	{
		throw std::runtime_error("Enter a nonnegative integer");
	}

	return Result;
}

void UiLayout::ArrangeGridColumns(Controls::Grid const& Grid, int Count)
{
	if (Grid.ColumnDefinitions().Size() == uint32_t(Count))
	{
		return;
	}

	Grid.ColumnDefinitions().Clear();
	Grid.RowDefinitions().Clear();

	for (int Index = 0; Index < Count; ++Index)
	{
		Controls::ColumnDefinition Column;
		Column.Width(UiLayout::Star());
		Grid.ColumnDefinitions().Append(Column);
	}

	uint32_t Size = Grid.Children().Size();

	for (uint32_t Index = 0; Index < (Size + Count - 1) / Count; ++Index)
	{
		Controls::RowDefinition Row;
		Row.Height(UiLayout::Auto());
		Grid.RowDefinitions().Append(Row);
	}

	for (uint32_t Index = 0; Index < Size; ++Index)
	{
		Xaml::FrameworkElement Child = Grid.Children().GetAt(Index).as<Xaml::FrameworkElement>();
		Controls::Grid::SetColumn(Child, int(Index % Count));
		Controls::Grid::SetRow(Child, int(Index / Count));
	}
}

Xaml::GridLength UiLayout::Auto()
{
	return {0, Xaml::GridUnitType::Auto};
}

Controls::Grid UiLayout::Columns(std::initializer_list<Xaml::GridLength> Widths)
{
	Controls::Grid Result;
	Result.ColumnSpacing(12);

	for (Xaml::GridLength Width : Widths)
	{
		Controls::ColumnDefinition Definition;
		Definition.Width(Width);
		Result.ColumnDefinitions().Append(Definition);
	}

	return Result;
}

Xaml::GridLength UiLayout::Pixels(double Size)
{
	return {Size, Xaml::GridUnitType::Pixel};
}

Controls::Grid UiLayout::Rows(std::initializer_list<Xaml::GridLength> Heights)
{
	Controls::Grid Result;
	Result.RowSpacing(10);

	for (Xaml::GridLength Height : Heights)
	{
		Controls::RowDefinition Definition;
		Definition.Height(Height);
		Result.RowDefinitions().Append(Definition);
	}

	return Result;
}

Xaml::GridLength UiLayout::Star(double Weight)
{
	return {Weight, Xaml::GridUnitType::Star};
}

Controls::ComboBox UiLayout::Combo(std::vector<hstring> const& Items, int Selected)
{
	Controls::ComboBox Result;
	Result.HorizontalAlignment(Xaml::HorizontalAlignment::Stretch);
	for (winrt::hstring const& Item : Items)
	{
		Result.Items().Append(box_value(Item));
	}

	Result.SelectedIndex(Selected);
	return Result;
}

Controls::TextBlock UiLayout::Label(hstring const& Text, double Size)
{
	Controls::TextBlock Result;
	Result.Text(Text);
	Result.FontSize(Size);
	Result.TextWrapping(Xaml::TextWrapping::Wrap);
	return Result;
}

Controls::ScrollViewer UiLayout::Scroll(Xaml::UIElement const& Content)
{
	Controls::ScrollViewer Result;
	Result.Content(Content);
	Result.HorizontalContentAlignment(Xaml::HorizontalAlignment::Stretch);
	Result.VerticalScrollBarVisibility(Controls::ScrollBarVisibility::Auto);
	return Result;
}

Controls::StackPanel UiLayout::Stack(bool Horizontal, double Spacing)
{
	Controls::StackPanel Result;
	Result.Orientation(Horizontal ? Controls::Orientation::Horizontal : Controls::Orientation::Vertical);
	Result.Spacing(Spacing);
	return Result;
}

Controls::ListViewItem UiLayout::ListRow(hstring const& Text)
{
	// Equal boxed strings can produce a cyclic WinUI automation sibling chain.
	// A container has reference identity even when two rows display equal text.
	Controls::ListViewItem Item;
	Item.Content(box_value(Text));
	return Item;
}

void UiLayout::SetListRows(Controls::ListView const& List, std::vector<hstring> const& Rows)
{
	if (!List.ItemTemplate())
	{
		static Xaml::DataTemplate Template =
			Xaml::Markup::XamlReader::Load(
				LR"(<DataTemplate xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"><TextBlock /></DataTemplate>)")
				.as<Xaml::DataTemplate>();
		List.ItemTemplate(Template);

		List.ContainerContentChanging(UpdateListContainer);
	}

	std::vector<IInspectable> Items;
	Items.reserve(Rows.size());
	for (winrt::hstring const& Text : Rows)
	{
		Items.push_back(make<ListText>(Text));
	}

	List.ItemsSource(single_threaded_observable_vector<IInspectable>(std::move(Items)));
}

Controls::Grid VehicleFilterControls::Build(bool Chinese, VehicleFilterControls& Filters,
											std::function<void()> Changed, bool Sidebar)
{
	Controls::Grid Page =
		UiLayout::Rows(Sidebar ? std::initializer_list<Xaml::GridLength>{UiLayout::Auto(), UiLayout::Auto(),
																		 UiLayout::Auto(), UiLayout::Auto()}
							   : std::initializer_list<Xaml::GridLength>{UiLayout::Auto(), UiLayout::Auto()});
	Filters.Search = Controls::TextBox();
	Filters.Search.PlaceholderText(UiText::Translate(Chinese, "Vehicle.Search"));
	Page.Children().Append(Filters.Search);
	Filters.Nation =
		UiLayout::Combo({UiText::Translate(Chinese, "Filter.AllNations"), L"ussr", L"germany", L"usa",
						 L"china", L"france", L"uk", L"japan", L"czech", L"sweden", L"poland", L"italy"});
	std::vector<winrt::hstring> Tiers{UiText::Translate(Chinese, "Filter.AllTiers")};
	for (int Tier = 1; Tier <= 11; ++Tier)
	{
		Tiers.push_back(UiText::HString(std::to_string(Tier)));
	}

	Filters.Tier = UiLayout::Combo(Tiers);
	Filters.Class = UiLayout::Combo(
		{UiText::Translate(Chinese, "Filter.AllClasses"), UiText::Translate(Chinese, "Filter.Light"),
		 UiText::Translate(Chinese, "Filter.Medium"), UiText::Translate(Chinese, "Filter.Heavy"),
		 UiText::Translate(Chinese, "Filter.Td"), UiText::Translate(Chinese, "Filter.Spg")});
	Filters.Kind = UiLayout::Combo(
		{UiText::Translate(Chinese, "Filter.Regular"), UiText::Translate(Chinese, "Filter.Gold"),
		 UiText::Translate(Chinese, "Filter.Silver"), UiText::Translate(Chinese, "Filter.Reward"),
		 UiText::Translate(Chinese, "Filter.Unavailable")});
	Filters.Sort = UiLayout::Combo({UiText::Translate(Chinese, "Filter.Name"),
									UiText::Translate(Chinese, "Filter.TierAscending"),
									UiText::Translate(Chinese, "Filter.TierDescending")});

	if (Sidebar)
	{
		AddFilterChoices(Page, {Filters.Nation, Filters.Tier}, 1);
		AddFilterChoices(Page, {Filters.Class, Filters.Kind}, 2);
		Controls::Grid::SetRow(Filters.Sort, 3);
		Page.Children().Append(Filters.Sort);
	}
	else
	{
		Controls::Grid Choices = AddFilterChoices(
			Page, {Filters.Nation, Filters.Tier, Filters.Class, Filters.Kind, Filters.Sort}, 1);

		Choices.SizeChanged(ResizeFilterChoices);
	}

	Filters.Search.TextChanged(std::bind(Changed));
	for (Controls::ComboBox const& Filter :
		 {Filters.Nation, Filters.Tier, Filters.Class, Filters.Kind, Filters.Sort})
	{
		Filter.SelectionChanged(std::bind(Changed));
	}

	return Page;
}

VehicleFilter VehicleFilterControls::Read(VehicleFilterControls const& Filters)
{
	static char const* Kinds[] = {"", "gold", "silver", "reward", "unavailable"};
	return {TextUtils::Lower(UiText::String(Filters.Search.Text())),
			Kinds[std::clamp(Filters.Kind.SelectedIndex(), 0, 4)],
			Filters.Nation.SelectedIndex() - 1,
			std::max(0, Filters.Tier.SelectedIndex()),
			std::max(0, Filters.Class.SelectedIndex()),
			std::max(0, Filters.Sort.SelectedIndex())};
}
