#include "EditorWindow.h"

using Controls::Button;
using Controls::Grid;
using Controls::ListView;
using Controls::Pivot;
using Controls::PivotItem;
using Controls::TextBox;
using winrt::box_value;
using winrt::hstring;
using winrt::unbox_value;

static void ResizeVehicleCommands(IInspectable const& Sender, Xaml::SizeChangedEventArgs const& Event)
{
	float Width = Event.NewSize().Width;
	UiLayout::ArrangeGridColumns(Sender.as<Grid>(), Width >= 940 ? 6 : Width >= 550 ? 3 : 2);
}

void EditorWindow::ChooseGameFolder()
{
	FileSystem::path Path = UiFiles::PickFile(Window, false, L"Folder", L"*", L"", true);
	if (!Path.empty())
	{
		GamePath.Text(Path.wstring());
	}
}

void EditorWindow::ReloadVehicleCatalog()
{
	if (!Working)
	{
		ScanGame();
	}
}

void EditorWindow::ActivateSelectedVehicleTab()
{
	ActivateVehicleTab(VehicleTabs.SelectedIndex());
}

void EditorWindow::ActivateVehicleTab(int Index)
{
	RequireTextEdits();
	DeactivateArmor();
	++ParameterGeneration;
	for (EditorWindow::ParameterBinding const& Binding : ParameterBindings)
	{
		Performance.WatchRetired(Binding.Input);
	}

	ParameterBindings.clear();
	CurrentVehicleTab = std::clamp(Index, 0, 2);
	if (CurrentPage != 0 || !VehicleTabs)
	{
		return;
	}

	ParameterItem.Content(nullptr);
	XmlItem.Content(nullptr);
	ArmorItem.Content(nullptr);

	if (ActiveVehicle >= GameCatalog.GetVehicles().size())
	{
		Controls::TextBlock Prompt = UiLayout::Label(Tr("Vehicle.SelectFirst"));

		if (CurrentVehicleTab == 0)
		{
			ParameterItem.Content(Prompt);
		}
		else if (CurrentVehicleTab == 1)
		{
			XmlItem.Content(Prompt);
		}
		else
		{
			ArmorItem.Content(Prompt);
		}

		return;
	}

	if (CurrentVehicleTab == 0)
	{
		ParameterItem.Content(BuildParameterPage());
	}
	else if (CurrentVehicleTab == 1)
	{
		XmlItem.Content(BuildXmlPage());
	}
	else
	{
		ArmorItem.Content(BuildModelPanel());
		LoadModel();
	}
}

Grid EditorWindow::BuildVehiclePage()
{
	UiPerformance::Scope Timing = Performance.Measure("Vehicle.BuildPage");
	BuildingVehicle = true;
	Controls::Grid Page = UiLayout::Columns({UiLayout::Pixels(330), UiLayout::Star()});
	Page.Margin({8, 0, 0, 0});
	Controls::Grid Sidebar = UiLayout::Rows(
		{UiLayout::Auto(), UiLayout::Auto(), UiLayout::Auto(), UiLayout::Auto(), UiLayout::Star()});
	Sidebar.Children().Append(UiLayout::Label(Tr("Vehicle.GameFolder"), 14));
	GamePath = TextBox();
	GamePath.Text(Preferences.GameFolder.wstring());
	GamePath.PlaceholderText(Tr("Vehicle.GameFolderHint"));
	Grid::SetRow(GamePath, 1);
	Sidebar.Children().Append(GamePath);
	Controls::Grid Location = UiLayout::Columns({UiLayout::Star(), UiLayout::Star()});

	Controls::Button Browse =
		Button("Vehicle.Browse", std::bind_front(&EditorWindow::ChooseGameFolder, this));

	Browse.HorizontalAlignment(Xaml::HorizontalAlignment::Stretch);
	Location.Children().Append(Browse);

	Controls::Button Load =
		Button("Vehicle.Load", std::bind_front(&EditorWindow::ReloadVehicleCatalog, this));

	Load.HorizontalAlignment(Xaml::HorizontalAlignment::Stretch);
	Grid::SetColumn(Load, 1);
	Location.Children().Append(Load);
	Grid::SetRow(Location, 2);
	Sidebar.Children().Append(Location);

	Controls::Grid Filters =
		VehicleFilterControls::Build(Preferences.Chinese, VehicleFilters,
									 std::bind_front(&EditorWindow::OnVehicleFilterChanged, this), true);

	Grid::SetRow(Filters, 3);
	Sidebar.Children().Append(Filters);
	VehicleList = ListView();
	Grid::SetRow(VehicleList, 4);
	Sidebar.Children().Append(VehicleList);
	Page.Children().Append(Sidebar);
	Controls::Grid Editor = UiLayout::Rows({UiLayout::Auto(), UiLayout::Auto(), UiLayout::Star()});
	Grid::SetColumn(Editor, 1);
	Page.Children().Append(Editor);
	Grid Actions;
	Actions.ColumnSpacing(6);
	Actions.RowSpacing(6);

	std::vector<Controls::Button> Commands{
		Button("Vehicle.Save", std::bind_front(&EditorWindow::ApplyVehicleChanges, this)),
		Button("Vehicle.ResetAll", std::bind_front(&EditorWindow::ResetAllVehicles, this)),
		Button("Vehicle.ExportAll", std::bind_front(&EditorWindow::ExportChanges, this, false)),
		Button("Vehicle.ImportAll", std::bind_front(&EditorWindow::ImportChanges, this, false)),
		Button("Vehicle.ImportSelected", std::bind_front(&EditorWindow::ImportChanges, this, true)),
		Button("Vehicle.ExportSelected", std::bind_front(&EditorWindow::ExportChanges, this, true))};

	static char const* Captions[] = {"Vehicle.Save",
									 "Vehicle.ResetAll",
									 "Vehicle.ExportAllCaption",
									 "Vehicle.ImportAllCaption",
									 "Vehicle.ImportSelectedCaption",
									 "Vehicle.ExportSelectedCaption"};

	for (size_t Index = 0; Index < Commands.size(); ++Index)
	{
		Controls::Button const& Command = Commands[Index];
		Xaml::Automation::AutomationProperties::SetName(Command, unbox_value<hstring>(Command.Content()));
		Controls::TextBlock Caption = UiLayout::Label(Tr(Captions[Index]), 12);
		Caption.TextAlignment(Xaml::TextAlignment::Center);
		Command.Content(Caption);
		Command.HorizontalAlignment(Xaml::HorizontalAlignment::Stretch);
		Command.VerticalAlignment(Xaml::VerticalAlignment::Stretch);
		Command.MinHeight(46);
		Command.Padding({6, 5, 6, 5});
		Actions.Children().Append(Command);
	}

	UiLayout::ArrangeGridColumns(Actions, 6);

	Actions.SizeChanged(ResizeVehicleCommands);

	Editor.Children().Append(Actions);
	VehicleTitle = UiLayout::Label(Tr("Vehicle.SelectFirst"), 24);
	Grid::SetRow(VehicleTitle, 1);
	Editor.Children().Append(VehicleTitle);
	VehicleTabs = Pivot();
	ParameterItem = PivotItem();
	ParameterItem.Header(box_value(Tr("Tab.Parameters")));
	XmlItem = PivotItem();
	XmlItem.Header(box_value(Tr("Tab.Xml")));
	ArmorItem = PivotItem();
	ArmorItem.Header(box_value(Tr("Tab.Armor")));
	for (Controls::PivotItem Item : {ParameterItem, XmlItem, ArmorItem})
	{
		VehicleTabs.Items().Append(Item);
	}

	VehicleTabs.SelectedIndex(CurrentVehicleTab);
	Grid::SetRow(VehicleTabs, 2);
	Editor.Children().Append(VehicleTabs);

	VehicleTabs.SelectionChanged(std::bind(&EditorWindow::OnVehicleSelectionChanged, this));

	VehicleList.SelectionChanged(std::bind(&EditorWindow::OnVehicleTabChanged, this));

	RefreshVehicles();
	BuildingVehicle = false;

	if (ActiveVehicle < GameCatalog.GetVehicles().size())
	{
		std::vector<size_t>::iterator Found =
			std::find(VehicleRows.begin(), VehicleRows.end(), ActiveVehicle);
		if (Found != VehicleRows.end())
		{
			VehicleList.SelectedIndex(int(Found - VehicleRows.begin()));
		}

	}

	ActivateVehicleTab(CurrentVehicleTab);

	return Page;
}

void EditorWindow::EnsureVehicleListings()
{
	if (ParameterRules)
	{
		VehicleListings.Refresh(GameCatalog, VehicleData, *ParameterRules);
	}
}

void EditorWindow::OnVehicleFilterChanged()
{
	if (!BuildingVehicle)
	{
		Run(std::bind_front(&EditorWindow::RefreshVehicles, this));
	}
}

void EditorWindow::OnVehicleSelectionChanged()
{
	if (!BuildingVehicle && VehicleTabs.SelectedIndex() != CurrentVehicleTab)
	{
		Run(std::bind_front(&EditorWindow::ActivateSelectedVehicleTab, this));
	}
}

void EditorWindow::OnVehicleTabChanged()
{
	if (!BuildingVehicle)
	{
		Run(std::bind_front(&EditorWindow::SelectVehicle, this));
	}
}

void EditorWindow::RefreshVehicles()
{
	UiPerformance::Scope Timing = Performance.Measure("Vehicle.RefreshList");
	if (!VehicleList)
	{
		return;
	}

	bool PreviousBuilding = BuildingVehicle;
	BuildingVehicle = true;
	size_t Previous = ActiveVehicle;
	std::vector<size_t> PreviousRows = std::move(VehicleRows);
	VehicleRows.clear();
	EnsureVehicleListings();
	VehicleRows = VehicleListings.Select(VehicleFilterControls::Read(VehicleFilters));
	std::vector<hstring> Labels;
	Labels.reserve(VehicleRows.size());

	for (unsigned long long Index : VehicleRows)
	{
		Vehicle const& Vehicle = GameCatalog.GetVehicles()[Index];
		int Tier = VehicleListings.At(Index).Tier;
		Labels.push_back(
			UiText::HString(Vehicle.DisplayName + " · " + std::to_string(Tier) + "\n" + Vehicle.Name));
	}

	if (!VehicleList.ItemsSource() || VehicleRows != PreviousRows || Labels != VehicleLabels)
	{
		VehicleLabels = Labels;
		UiLayout::SetListRows(VehicleList, Labels);
	}

	std::vector<size_t>::iterator Found = std::find(VehicleRows.begin(), VehicleRows.end(), Previous);

	if (Found != VehicleRows.end())
	{
		int Index = int(Found - VehicleRows.begin());
		if (VehicleList.SelectedIndex() != Index)
		{
			VehicleList.SelectedIndex(Index);
		}

	}
	else if (Previous != SIZE_MAX)
	{
		ActiveVehicle = SIZE_MAX;
		VehicleTitle.Text(Tr("Vehicle.SelectFirst"));
		ActivateVehicleTab(CurrentVehicleTab);
	}

	BuildingVehicle = PreviousBuilding;
}

void EditorWindow::SelectVehicle()
{
	UiPerformance::Scope Timing = Performance.Measure("Vehicle.Select");
	int32_t Index = VehicleList.SelectedIndex();
	if (Index < 0 || size_t(Index) >= VehicleRows.size())
	{
		return;
	}

	if (ActiveVehicle == VehicleRows[Index])
	{
		return;
	}

	if (!FlushTextEdits())
	{
		BuildingVehicle = true;
		std::vector<size_t>::iterator Previous =
			std::find(VehicleRows.begin(), VehicleRows.end(), ActiveVehicle);
		VehicleList.SelectedIndex(Previous == VehicleRows.end() ? -1 : int(Previous - VehicleRows.begin()));
		BuildingVehicle = false;
		RequireTextEdits();
	}

	ActiveVehicle = VehicleRows[Index];
	VehicleTitle.Text(UiText::HString(GameCatalog.GetVehicles()[ActiveVehicle].DisplayName));
	ActivateVehicleTab(CurrentVehicleTab);
}
