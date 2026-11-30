#include "EditorWindow.h"
#include <fstream>
#include <shellapi.h>
#include <chrono>

using Controls::Button;
using Controls::ContentDialog;
using Controls::ContentDialogButton;
using Controls::ContentDialogResult;
using Controls::Grid;
using Controls::ListView;
using Controls::NavigationView;
using Controls::NavigationViewBackButtonVisible;
using Controls::NavigationViewItem;
using Controls::ProgressBar;
using Controls::ProgressRing;
using Controls::ScrollViewer;
using Controls::TextBox;
using winrt::box_value;
using winrt::fire_and_forget;
using winrt::hresult_error;
using winrt::hstring;
using winrt::make_weak;
using winrt::resume_background;

static bool IsWriteControlExpired(winrt::weak_ref<Controls::Control> const& Weak)
{
	return !Weak.get();
}

void EditorWindow::Initialize()
{
	Performance.SetEnabled(Preferences.ProfileUi);
	WasGameRunning = GameProcess::IsRunning();
	ParameterRules =
		std::make_unique<ParameterDefinitions>(UiFiles::ApplicationFolder() / L"Config/parameters.yaml");
	Window = Xaml::Window();
	Window.Title(Tr("Editor.Name"));
	Window.AppWindow().Resize({1540, 980});
	BuildShell();

	Window.AppWindow().Closing(std::bind(&EditorWindow::OnAppWindowClosing, this, std::placeholders::_2));

	Window.Closed(std::bind(&EditorWindow::OnEditorWindowClosed, this));

	Window.Activate();
	WriteStateTimer = Xaml::DispatcherTimer();
	WriteStateTimer.Interval(std::chrono::seconds(1));

	WriteStateTimer.Tick(std::bind(&EditorWindow::OnWriteStateTimerTick, this));

	WriteStateTimer.Start();
	EditTimer = Xaml::DispatcherTimer();
	EditTimer.Interval(std::chrono::milliseconds(250));

	EditTimer.Tick(std::bind(&EditorWindow::OnEditTimerTick, this));

	EditTimer.Start();
	if (WasGameRunning)
	{
		SetStatus(Tr("Game.ReadOnly"));
	}

	Log("Main window ready");
	RestoreSession();
}

void EditorWindow::ApplyTheme()
{
	using winrt::Windows::UI::Color;
	bool Dark = Root.ActualTheme() == Xaml::ElementTheme::Dark;
	Root.Background(Xaml::Media::SolidColorBrush(Dark ? Color{255, 32, 32, 32} : Color{255, 250, 250, 250}));
	Color Accent{255, uint8_t(Preferences.Accent >> 16), uint8_t(Preferences.Accent >> 8),
				 uint8_t(Preferences.Accent)};
	Root.Resources().Insert(box_value(L"SystemAccentColor"), box_value(Accent));

	for (wchar_t const* Name :
		 {L"AccentFillColorDefaultBrush", L"AccentFillColorSecondaryBrush", L"AccentFillColorTertiaryBrush",
		  L"SystemControlHighlightAccentBrush", L"SystemControlForegroundAccentBrush"})
	{
		Root.Resources().Insert(box_value(Name), Xaml::Media::SolidColorBrush(Accent));
	}
}

ScrollViewer EditorWindow::BuildSettingsPage()
{
	Controls::StackPanel Page = UiLayout::Stack(false, 16);
	Page.Margin({20, 10, 20, 20});
	Page.Children().Append(UiLayout::Label(Tr("Navigation.Settings"), 26));
	Controls::ComboBox Language = UiLayout::Combo({L"简体中文", L"English"}, Preferences.Chinese ? 0 : 1);
	Language.Header(box_value(Tr("Settings.Language")));
	Page.Children().Append(Language);
	Controls::ComboBox Theme = UiLayout::Combo(
		{Tr("Settings.System"), Tr("Settings.Light"), Tr("Settings.Dark")}, Preferences.Theme);
	Theme.Header(box_value(Tr("Settings.Theme")));
	Page.Children().Append(Theme);
	TextBox Accent;
	Accent.Header(box_value(Tr("Settings.Accent")));
	wchar_t Hex[9]{};
	swprintf_s(Hex, L"%06X", Preferences.Accent & 0xffffff);
	Accent.Text(Hex);
	Page.Children().Append(Accent);

	Page.Children().Append(Button("Settings.Save", std::bind_front(&EditorWindow::SaveSettingsFromControls,
																   this, Language, Theme, Accent)));

	Page.Children().Append(UiLayout::Label(
		Tr("Settings.CacheLocation") + UiText::HString(FileIO::PathUtf8(Preferences.CacheFolder)), 12));

	return UiLayout::Scroll(Page);
}

void EditorWindow::BuildShell()
{
	ResetPageCache();
	Root = UiLayout::Rows({UiLayout::Star(), UiLayout::Auto()});
	Root.Padding({8, 8, 12, 8});
	Root.Language(Preferences.Chinese ? L"zh-CN" : L"en-US");
	Root.RequestedTheme(Preferences.Theme == 1	 ? Xaml::ElementTheme::Light
						: Preferences.Theme == 2 ? Xaml::ElementTheme::Dark
												 : Xaml::ElementTheme::Default);
	ApplyTheme();
	Root.ActualThemeChanged(std::bind(&EditorWindow::ApplyTheme, this));
	Navigation = NavigationView();
	Navigation.PaneDisplayMode(Controls::NavigationViewPaneDisplayMode::LeftCompact);
	Navigation.IsBackButtonVisible(NavigationViewBackButtonVisible::Collapsed);

	for (char const* Key : {"Navigation.Vehicle", "Navigation.Save"})
	{
		NavigationViewItem Item;
		Item.Content(box_value(Tr(Key)));
		Item.Icon(Controls::SymbolIcon(Navigation.MenuItems().Size() == 0 ? Controls::Symbol::Edit
																		  : Controls::Symbol::Save));
		Navigation.MenuItems().Append(Item);
	}

	Navigation.Loaded(std::bind(&EditorWindow::OnPaneDisplayModeChanged, this));

	Navigation.SelectionChanged(
		std::bind(&EditorWindow::OnNavigationSelectionChanged, this, std::placeholders::_2));

	Root.Children().Append(Navigation);
	Controls::Grid Footer =
		UiLayout::Columns({UiLayout::Pixels(20), UiLayout::Star(), UiLayout::Pixels(230)});
	Busy = ProgressRing();
	Busy.Width(18);
	Busy.Height(18);
	Busy.IsActive(Working);
	Footer.Children().Append(Busy);
	Status = UiLayout::Label(Tr("General.Ready"), 12);
	Grid::SetColumn(Status, 1);
	Footer.Children().Append(Status);
	WorkProgress = ProgressBar();
	WorkProgress.Minimum(0);
	WorkProgress.Maximum(100);
	WorkProgress.IsIndeterminate(Working);
	WorkProgress.VerticalAlignment(Xaml::VerticalAlignment::Center);
	WorkProgress.Visibility(Working ? Xaml::Visibility::Visible : Xaml::Visibility::Collapsed);
	Grid::SetColumn(WorkProgress, 2);
	Footer.Children().Append(WorkProgress);
	Navigation.IsEnabled(!Working);
	Grid::SetRow(Footer, 1);
	Root.Children().Append(Footer);
	Window.Content(Root);

	if (!NativeDefaults)
	{
		Navigation.IsPaneVisible(false);
		Navigation.Content(BuildBaselinePage());
		return;
	}

	if (CurrentPage < 2)
	{
		Navigation.SelectedItem(Navigation.MenuItems().GetAt(CurrentPage));
	}
	else
	{
		Navigation.SelectedItem(Navigation.SettingsItem());
	}

	if (!Navigation.Content())
	{
		ShowPage(CurrentPage);
	}
}

void EditorWindow::OnAppWindowClosing(winrt::Microsoft::UI::Windowing::AppWindowClosingEventArgs const& Event)
{
	if (AllowClose)
	{
		return;
	}

	Event.Cancel(true);

	if (Working)
	{
		CancelWork = true;
		CloseRequested = true;
		SetStatus(Tr("General.Finishing"));
	}
	else if (!ClosePromptOpen)
	{
		RequestClose();
	}
}

void EditorWindow::OnEditorWindowClosed()
{
	CancelWork = true;
	if (WriteStateTimer)
	{
		WriteStateTimer.Stop();
	}

	if (EditTimer)
	{
		EditTimer.Stop();
	}

	DeactivateArmor();
}

void EditorWindow::OnNavigationSelectionChanged(
	Controls::NavigationViewSelectionChangedEventArgs const& Event)
{
	Run(std::bind_front(&EditorWindow::SelectNavigationPage, this, std::cref(Event)));
}

void EditorWindow::OnPaneDisplayModeChanged()
{
	if (Controls::NavigationViewItem Item = Navigation.SettingsItem().try_as<NavigationViewItem>())
	{
		Item.Content(box_value(Tr("Navigation.Settings")));
		if (CurrentPage == 2)
		{
			Navigation.SelectedItem(Item);
		}

	}
}

fire_and_forget EditorWindow::RequestClose()
{
	std::shared_ptr<EditorWindow> Lifetime = shared_from_this();
	if (AllowClose)
	{
		co_return;
	}

	ClosePromptOpen = true;

	try
	{
		PendingTextEdits.clear();
		VehicleData.DiscardPending();
		XmlDrafts.clear();
		SaveData.Close();
		Performance.Flush(Preferences.CacheFolder / L"Logs/ui-performance.yaml");
		DeactivateArmor();
		AllowClose = true;
		Window.Close();
	}
	catch (...)
	{
		ClosePromptOpen = false;
		Run(RethrowCurrentException);
	}

	co_return;
}

void EditorWindow::ResetPageCache()
{
	DeactivateArmor();
	++ParameterGeneration;
	ParameterBindings.clear();
	if (Navigation)
	{
		Navigation.Content(nullptr);
	}

	if (PageHost)
	{
		PageHost.Children().Clear();
	}

	PageHost = nullptr;
	PageCache.fill(nullptr);
	WriteControls.clear();
	SaveTabs = nullptr;
	SaveTabDirty.fill(true);
	SavePath = nullptr;
	GarageList = AddList = OwnedCrewList = RecruitList = SaveFieldList = nullptr;
	BarracksTabs = nullptr;
	VehicleListings.Invalidate();
	InventoryRevision = RosterRevision = UINT64_MAX;
	GarageInventory.clear();
	Roster.clear();
	Candidates.clear();
	VehicleFilters = {};
	GarageFilters = {};
	AddFilters = {};
	CurrencyInputs.clear();
	VehicleTabs = nullptr;
	ParameterItem = XmlItem = ArmorItem = nullptr;
	VehicleList = nullptr;
	SelectedXmlNode = nullptr;
	XmlTree = nullptr;
	XmlValue = nullptr;
	TreeAddresses.clear();
}

void EditorWindow::SaveSettingsFromControls(Controls::ComboBox const& Language,
											Controls::ComboBox const& Theme, Controls::TextBox const& Accent)
{
	std::string Value = TextUtils::Trim(UiText::String(Accent.Text()));
	if (Value.starts_with('#'))
	{
		Value.erase(0, 1);
	}

	if (Value.size() != 6 || Value.find_first_not_of("0123456789abcdefABCDEF") != Value.npos)
	{
		throw std::runtime_error("Enter a six-digit RRGGBB color");
	}

	Settings Updated = Preferences;
	Updated.Chinese = Language.SelectedIndex() == 0;
	Updated.Theme = Theme.SelectedIndex();
	Updated.Accent = 0xff000000 | uint32_t(std::stoul(Value, nullptr, 16));
	Updated.Save();
	Preferences = std::move(Updated);
	BuildShell();
}

void EditorWindow::SelectNavigationPage(Controls::NavigationViewSelectionChangedEventArgs const& Event)
{
	if (Event.IsSettingsSelected())
	{
		ShowPage(2);
	}
	else
	{
		uint32_t Index{};
		if (Navigation.MenuItems().IndexOf(Event.SelectedItem(), Index))
		{
			ShowPage(int(Index));
		}

	}
}

void EditorWindow::ShowPage(int Index)
{
	UiPerformance::Scope Timing = Performance.Measure("Navigation.ShowPage", std::to_string(Index));

	if (!NativeDefaults)
	{
		Navigation.Content(BuildBaselinePage());
		return;
	}

	Index = std::clamp(Index, 0, 2);
	if (CurrentPage == Index && PageCache[Index])
	{
		return;
	}

	RequireTextEdits();
	DeactivateArmor();

	if (!PageHost)
	{
		PageHost = Grid();
		Navigation.Content(PageHost);
	}

	if (PageCache[CurrentPage])
	{
		PageCache[CurrentPage].Visibility(Xaml::Visibility::Collapsed);
	}

	CurrentPage = Index;
	bool Reused = bool(PageCache[Index]);

	if (!PageCache[Index])
	{
		if (Index == 0)
		{
			PageCache[Index] = BuildVehiclePage();
		}
		else if (Index == 1)
		{
			PageCache[Index] = BuildSavePage();
		}
		else
		{
			PageCache[Index] = BuildSettingsPage();
		}

		PageHost.Children().Append(PageCache[Index]);
	}

	PageCache[Index].Visibility(Xaml::Visibility::Visible);
	if (Reused && Index == 0 && CurrentVehicleTab == 2)
	{
		ActivateVehicleTab(2);
	}
}

Controls::Button EditorWindow::Button(char const* Key, std::function<void()> Action)
{
	Controls::Button Result;
	Result.Content(box_value(Tr(Key)));
	std::string Name = std::string(Key);
	bool ReadOnly = Name == "Vehicle.Browse" || Name == "Vehicle.Load" || Name == "Save.Open" ||
					Name == "Save.LocateActiveSave" || Name == "Save.CloseSave";

	if (!ReadOnly)
	{
		Result.IsEnabled(!WasGameRunning);
		WriteControls.push_back(make_weak(Result.as<Controls::Control>()));
	}

	Result.Click(std::bind(&EditorWindow::RunButtonAction, this, std::move(Action), ReadOnly));

	return Result;
}

IAsyncOperation<bool> EditorWindow::Confirm(hstring Title, hstring Body)
{
	ContentDialog Dialog;
	Dialog.XamlRoot(Root.XamlRoot());
	Dialog.RequestedTheme(Root.ActualTheme());
	Dialog.Title(box_value(Title));
	Controls::ScrollViewer Scroller = UiLayout::Scroll(UiLayout::Label(Body));
	Scroller.MaxHeight(460);
	Dialog.Content(Scroller);
	Dialog.PrimaryButtonText(Tr("General.Continue"));
	Dialog.CloseButtonText(Tr("General.Cancel"));
	Dialog.DefaultButton(ContentDialogButton::Close);

	co_return co_await Dialog.ShowAsync() == ContentDialogResult::Primary;
}

void EditorWindow::InvokeButtonAction(std::function<void()> const& Action, bool ReadOnly)
{
	if (!ReadOnly)
	{
		GameProcess::EnsureWritesAllowed();
	}

	Action();
}

void EditorWindow::Log(std::string const& Text) noexcept
{
	try
	{
		if (GameProcess::IsRunning())
		{
			return;
		}

		GameProcess::EnsureWritesAllowed();
		FileSystem::create_directories(FileIO::NativePath(Preferences.CacheFolder / L"Logs"));
		GameProcess::EnsureWritesAllowed();
		std::ofstream Stream(FileIO::NativePath(Preferences.CacheFolder / L"Logs/editor.log"),
							 std::ios::app | std::ios::binary);
		Stream << TextUtils::Timestamp() << " " << Text << '\n';
	}
	catch (...)
	{
	}
}

fire_and_forget EditorWindow::Message(hstring Title, hstring Body)
{
	std::shared_ptr<EditorWindow> Lifetime = shared_from_this();
	ContentDialog Dialog;
	Dialog.XamlRoot(Root.XamlRoot());
	Dialog.RequestedTheme(Root.ActualTheme());
	Dialog.Title(box_value(Title));
	Controls::TextBlock Text = UiLayout::Label(Body);
	Text.IsTextSelectionEnabled(true);
	Controls::ScrollViewer Scroller = UiLayout::Scroll(Text);
	Scroller.MaxHeight(480);
	Dialog.Content(Scroller);
	Dialog.CloseButtonText(Tr("General.Close"));

	try
	{
		co_await Dialog.ShowAsync();
	}
	catch (...)
	{
		SetStatus(Body);
	}
}

void EditorWindow::RethrowCurrentException()
{
	throw;
}

void EditorWindow::Run(std::function<void()> const& Action)
{
	try
	{
		Action();
	}
	catch (hresult_error const& Error)
	{
		Log(UiText::String(Error.message()));
		Message(Tr("General.Failed"), Error.message());
	}
	catch (std::exception const& Error)
	{
		Log(Error.what());
		Message(Tr("General.Failed"), UiText::HString(Error.what()));
	}
}

void EditorWindow::RunAction(void (EditorWindow::*Action)())
{
	Run(std::bind_front(Action, this));
}

void EditorWindow::RunButtonAction(std::function<void()> const& Action, bool ReadOnly)
{
	Run(std::bind_front(&EditorWindow::InvokeButtonAction, this, std::cref(Action), ReadOnly));
}

std::vector<size_t> EditorWindow::SelectedIndices(ListView const& List) const
{
	std::vector<size_t> Result;
	if (!List)
	{
		return Result;
	}

	for (winrt::Windows::Foundation::IInspectable const& Item : List.SelectedItems())
	{
		uint32_t Index{};
		if (List.Items().IndexOf(Item, Index))
		{
			Result.push_back(Index);
		}

	}

	return Result;
}

void EditorWindow::SetStatus(hstring const& Text)
{
	if (Status)
	{
		Status.Text(Text);
	}
}

hstring EditorWindow::Tr(char const* Key) const
{
	return UiText::Translate(Preferences.Chinese, Key);
}

void EditorWindow::OnEditTimerTick()
{
	if (!Working && !WasGameRunning)
	{
		FlushTextEdits(false);
	}
}

void EditorWindow::OnWriteStateTimerTick()
{
	if (Working)
	{
		return;
	}

	bool Running = GameProcess::IsRunning();
	std::erase_if(WriteControls, IsWriteControlExpired);
	if (Running == WasGameRunning)
	{
		return;
	}

	for (const winrt::weak_ref<Controls::Control>& Weak : WriteControls)
	{
		if (Controls::Control Button = Weak.get())
		{
			Button.IsEnabled(!Running);
		}

	}

	for (EditorWindow::ParameterBinding const& Binding : ParameterBindings)
	{
		Binding.Input.IsReadOnly(Running);
	}

	if (CurrentPage == 0 && CurrentVehicleTab == 1 && SelectedXmlNode && XmlValue)
	{
		XmlValue.IsReadOnly(Running ||
							VehicleWorkspace::IsReadOnly(VehicleWorkspace::Resolve(
								VehicleData.Document(ActiveDocument).Current, SelectedXmlAddress)));
	}

	if (ArmorVisible() && ArmorThickness && ArmorMaterials)
	{
		ArmorThickness.IsReadOnly(Running || !ArmorFields.contains(uint32_t(ArmorMaterials.SelectedIndex())));
	}

	if (Running != WasGameRunning)
	{
		WasGameRunning = Running;
		SetStatus(Tr(Running ? "Game.ReadOnly" : "General.Ready"));
	}
}

void EditorWindow::ReportCatalogScan(std::shared_ptr<EditorWindow> const& Lifetime,
									 winrt::Microsoft::UI::Dispatching::DispatcherQueue const& Queue,
									 winrt::hstring const& LoadingCaption,
									 std::chrono::steady_clock::time_point& LastReport,
									 std::string const& Detail)
{
	if (CancelWork)
	{
		throw std::runtime_error("Loading cancelled");
	}

	std::chrono::steady_clock::time_point Now = std::chrono::steady_clock::now();

	if (Now - LastReport >= std::chrono::milliseconds(100))
	{
		LastReport = Now;
		Queue.TryEnqueue(
			std::bind_front(&EditorWindow::ShowCatalogScanDetail, Lifetime, LoadingCaption, Detail));
	}
}

IAsyncAction EditorWindow::ScanGame()
{
	std::shared_ptr<EditorWindow> Lifetime = shared_from_this();
	if (Working)
	{
		co_return;
	}

	try
	{
		RequireTextEdits();
		if (!XmlDrafts.empty())
		{
			throw std::runtime_error(UiText::String(Tr("Xml.ApplyBeforeReload")));
		}

		DeactivateArmor();
		FileSystem::path Path = FileSystem::path(GamePath.Text().c_str());
		if (!FileSystem::is_regular_file(Path / L"paths.xml"))
		{
			throw std::runtime_error(UiText::String(Tr("Vehicle.InvalidGame")));
		}

		SetWorking(true, "Vehicle.Loading");
		CancelWork = false;
		winrt::apartment_context UiThread;
		std::unique_ptr<Catalog> Loaded = std::make_unique<Catalog>();
		VehicleWorkspace LoadedData;
		CrewCatalog LoadedCrew;
		FileSystem::path Overrides;
		FileSystem::path CacheFolder = Preferences.CacheFolder;
		winrt::Microsoft::UI::Dispatching::DispatcherQueue Queue = Root.DispatcherQueue();
		hstring LoadingCaption = Tr("Vehicle.Loading");
		std::exception_ptr Failure;
		co_await resume_background();

		try
		{
			std::chrono::steady_clock::time_point LastReport = std::chrono::steady_clock::now();

			Loaded->Scan(Path,
						 std::bind_front(&EditorWindow::ReportCatalogScan, this, std::cref(Lifetime),
										 std::cref(Queue), std::cref(LoadingCaption), std::ref(LastReport)));

			LoadedCrew.Scan(*Loaded);
			DataSection Paths = DataSection::Parse(FileIO::Read(Path / L"paths.xml"));

			if (Section* Entries = Paths.GetRoot().Child("Paths"))
			{
				for (Section const& Entry : Entries->Children)
				{
					if (Entry.Name == "Path" &&
						TextUtils::Lower(Entry.Value).find("res_mod") != std::string::npos)
					{
						Overrides =
							FileSystem::absolute(Path / TextUtils::Wide(Entry.Value)).lexically_normal();
						break;
					}

				}

			}

			if (Overrides.empty())
			{
				throw std::runtime_error("paths.xml contains no loose modification directory");
			}

			FileSystem::path Relative =
				Overrides.lexically_relative(FileSystem::absolute(Path).lexically_normal());
			if (Relative.empty() || Relative.is_absolute() || *Relative.begin() == L"..")
			{
				throw std::runtime_error(
					"The override directory must be inside the selected game installation");
			}

			std::string RootName = TextUtils::Lower(FileIO::PathUtf8(Loaded->GetResources().GetGameRoot()));
			FileSystem::path Cache =
				CacheFolder /
				TextUtils::Wide("workspace-" +
								std::to_string(BinaryData::Crc32(Bytes(RootName.begin(), RootName.end()))) +
								".ohcache");
			LoadedData.Open(*Loaded, NativeDefaults.get(), Cache, Overrides);
			if (CancelWork)
			{
				throw std::runtime_error("Loading cancelled");
			}

		}
		catch (...)
		{
			Failure = std::current_exception();
		}

		co_await UiThread;
		if (Failure)
		{
			std::rethrow_exception(Failure);
		}

		GameCatalog = std::move(*Loaded);
		VehicleData = std::move(LoadedData);
		VehicleData.RebindCatalog(GameCatalog);
		CrewNames = std::move(LoadedCrew);
		Preferences.GameFolder = GameCatalog.GetResources().GetGameRoot();
		Preferences.OverrideFolder = Overrides;
		ActiveVehicle = SIZE_MAX;
		ActiveDocument.clear();
		ResetPageCache();
		if (!GameProcess::IsRunning())
		{
			Preferences.Save();
		}

		ShowPage(0);
		SetWorking(false);
		SetStatus(UiText::HString(std::to_string(GameCatalog.GetVehicles().size())) +
				  Tr("Vehicle.LoadedCount"));
		if (GameProcess::IsRunning())
		{
			SetStatus(Tr("Game.ReadOnly"));
		}

		if (CloseRequested)
		{
			RequestClose();
		}

	}
	catch (...)
	{
		SetWorking(false);

		if (CloseRequested)
		{
			RequestClose();
		}
		else
		{
			Run(RethrowCurrentException);
		}

	}
}

void EditorWindow::ShowCatalogScanDetail(winrt::hstring const& LoadingCaption, std::string const& Detail)
{
	SetStatus(LoadingCaption + L" · " + UiText::HString(Detail));
}

fire_and_forget EditorWindow::ApplyVehicleChanges()
{
	std::shared_ptr<EditorWindow> Lifetime = shared_from_this();
	co_await ChangeGameFiles(false);
}

void EditorWindow::ExportChanges(bool Selected)
{
	RequireTextEdits();
	if (GameCatalog.GetVehicles().empty() || (Selected && ActiveVehicle >= GameCatalog.GetVehicles().size()))
	{
		throw std::runtime_error(UiText::String(Tr("Vehicle.SelectFirst")));
	}

	FileSystem::path Path =
		UiFiles::PickFile(Window, true, L"OffHanger vehicle changes", L"*.ohvehicles",
						  Selected ? L"selected.ohvehicles" : L"modified-vehicles.ohvehicles");
	if (Path.empty())
	{
		return;
	}

	VehicleData.ExportChanges(Path, Selected ? &GameCatalog.GetVehicles()[ActiveVehicle] : nullptr);
	SetStatus(Tr("Vehicle.Exported"));
}

void EditorWindow::ImportChanges(bool Selected)
{
	RequireTextEdits();
	if (GameCatalog.GetVehicles().empty() || (Selected && ActiveVehicle >= GameCatalog.GetVehicles().size()))
	{
		throw std::runtime_error(UiText::String(Tr("Vehicle.SelectFirst")));
	}

	if (!XmlDrafts.empty())
	{
		throw std::runtime_error(UiText::String(Tr("Xml.ApplyBeforeSave")));
	}

	FileSystem::path Path = UiFiles::PickFile(Window, false, L"OffHanger vehicle changes", L"*.ohvehicles");
	if (Path.empty())
	{
		return;
	}

	VehicleData.ImportChanges(Path, Selected ? &GameCatalog.GetVehicles()[ActiveVehicle] : nullptr);
	ActivateVehicleTab(CurrentVehicleTab);
	SetStatus(Tr("Vehicle.Imported"));
}

fire_and_forget EditorWindow::ResetAllVehicles()
{
	std::shared_ptr<EditorWindow> Lifetime = shared_from_this();
	co_await ChangeGameFiles(true);
}

fire_and_forget EditorWindow::ResetCurrentVehicle()
{
	std::shared_ptr<EditorWindow> Lifetime = shared_from_this();

	try
	{
		RequireTextEdits();
		if (ActiveVehicle >= GameCatalog.GetVehicles().size())
		{
			co_return;
		}

		if (!(co_await Confirm(Tr("Vehicle.ResetSelected"), Tr("Vehicle.ResetSelectedWarning"))))
		{
			co_return;
		}

		VehicleData.ResetVehicle(GameCatalog.GetVehicles()[ActiveVehicle]);
		ActivateVehicleTab(CurrentVehicleTab);
		SetStatus(Tr("Vehicle.Cached"));
	}
	catch (...)
	{
		Run(RethrowCurrentException);
	}
}
