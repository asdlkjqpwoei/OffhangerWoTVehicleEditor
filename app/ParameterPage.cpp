#include "EditorWindow.h"

using Controls::Button;
using Controls::ComboBox;
using Controls::Grid;
using Controls::Pivot;
using Controls::PivotItem;
using Controls::TextBox;
using winrt::box_value;
using winrt::make_weak;

static void ResizeParameterFields(IInspectable const& Sender, Xaml::SizeChangedEventArgs const& Event)
{
	UiLayout::ArrangeGridColumns(Sender.as<Grid>(), Event.NewSize().Width >= 960 ? 2 : 1);
}

void EditorWindow::ApplyPriceChoice(Controls::ComboBox const& Currency, Vehicle const& Vehicle)
{
	bool Gold = Currency.SelectedIndex() == 1;
	if (Gold == VehicleData.PriceCurrency(Vehicle))
	{
		return;
	}

	try
	{
		VehicleData.SetPriceCurrency(Vehicle, Gold);
	}
	catch (...)
	{
		Currency.SelectedIndex(VehicleData.PriceCurrency(Vehicle) ? 1 : 0);
		throw;
	}

	RefreshVehicles();
	SetStatus(Tr("Vehicle.Cached"));
}

Xaml::UIElement EditorWindow::BuildParameterCategory(std::vector<ParameterInfo> const& Fields,
													 Vehicle const& Vehicle, char const* Key,
													 uint64_t Generation)
{
	UiPerformance::Scope Timing = Performance.Measure("Parameters.BuildCategory", Key);
	Controls::StackPanel Content = UiLayout::Stack(false, 8);
	Content.Margin({0, 2, 10, 10});

	if (std::string(Key) == "gun")
	{
		DataSection Guns;
		Guns.SetRoot(VehicleData.Document(Vehicle.DefinitionPath).Current.GetRoot());
		Section SharedGuns;
		SharedGuns.Name = "guns";

		for (DocumentScope const& Scope : VehicleData.VehicleScopes(Vehicle))
		{
			if (Scope.Component == "guns")
			{
				SharedGuns.Children.push_back(
					VehicleWorkspace::Resolve(VehicleData.Document(Scope.Path).Current, Scope.Root));
			}

		}

		Guns.GetRoot().Children.push_back(std::move(SharedGuns));
		std::string MechanismKey = "Mechanism." + ParameterDefinitions::Mechanism(Guns);
		Content.Children().Append(UiLayout::Label(Tr("Parameters.Mechanism") + Tr(MechanismKey.c_str()), 12));
	}

	std::map<std::string, std::vector<ParameterInfo>> Groups;
	for (ParameterInfo const& Info : Fields)
	{
		if (Info.Category == Key)
		{
			Groups[Info.Field.Module + " · " + Info.Field.Document].push_back(Info);
		}

	}

	for (const std::pair<std::string const, std::vector<ParameterInfo>>& Pair : Groups)
	{
		const std::string& GroupKey = Pair.first;
		const std::vector<ParameterInfo>& Parameters = Pair.second;

		Controls::StackPanel Group = UiLayout::Stack(false, 6);
		Controls::TextBlock Source = UiLayout::Label(UiText::HString(GroupKey), 11);
		Source.IsTextSelectionEnabled(true);
		Group.Children().Append(Source);
		std::vector<std::string> Shared = Parameters.front().Field.SharedVehicles;

		if (Shared.size() > 1)
		{
			Controls::Expander Affected;
			Affected.HorizontalAlignment(Xaml::HorizontalAlignment::Stretch);
			Affected.HorizontalContentAlignment(Xaml::HorizontalAlignment::Stretch);
			Affected.Header(
				box_value(Tr("Parameters.Shared") + UiText::HString(std::to_string(Shared.size()))));
			std::string Names;

			for (std::string const& Name : Shared)
			{
				::Vehicle const* Definition = GameCatalog.ByName(Name);
				Names += (Definition ? Definition->DisplayName : Name) + " · " + Name + "\n";
			}

			Controls::TextBlock Text = UiLayout::Label(UiText::HString(Names), 12);
			Text.IsTextSelectionEnabled(true);
			Affected.Content(Text);
			Group.Children().Append(Affected);
		}

		Grid Fields;
		Fields.RowSpacing(6);
		Fields.ColumnSpacing(24);

		for (ParameterInfo const& Info : Parameters)
		{
			Controls::Grid Row = UiLayout::Columns({UiLayout::Star(), UiLayout::Pixels(210)});
			Controls::TextBlock Caption = UiLayout::Label(UiText::HString(Info.Label), 13);
			Caption.VerticalAlignment(Xaml::VerticalAlignment::Center);
			Controls::ToolTipService::SetToolTip(Caption, box_value(UiText::HString(Info.Help)));
			Row.Children().Append(Caption);
			Controls::StackPanel Editing = UiLayout::Stack(false, 2);
			TextBox Input;
			Input.IsReadOnly(WasGameRunning);
			// A different category may have edited this shared field before its UI was created.
			std::string const& Current =
				VehicleWorkspace::Resolve(VehicleData.Document(Info.Field.Document).Current,
										  Info.Field.Address)
					.Value;
			Input.Text(UiText::HString(ParameterDefinitions::DisplayValue(Info, Current)));
			Input.VerticalAlignment(Xaml::VerticalAlignment::Center);
			Controls::ToolTipService::SetToolTip(Input, box_value(UiText::HString(Info.Help)));
			Controls::TextBlock Error = UiLayout::Label(L"", 11);
			Error.Visibility(Xaml::Visibility::Collapsed);
			ParameterInfo EditableInfo = Info;
			EditableInfo.Field.SharedVehicles.clear();
			ParameterBindings.push_back({EditableInfo, Input});

			BindDeferredEdit(Input, std::bind_front(&EditorWindow::CommitParameterEdit, this, Error, Vehicle,
													std::move(EditableInfo), Generation));

			Editing.Children().Append(Input);
			Editing.Children().Append(Error);
			Grid::SetColumn(Editing, 1);
			Row.Children().Append(Editing);
			Fields.Children().Append(Row);
		}

		UiLayout::ArrangeGridColumns(Fields, 1);
		Fields.SizeChanged(ResizeParameterFields);
		Group.Children().Append(Fields);
		Controls::Expander Section;
		Section.HorizontalAlignment(Xaml::HorizontalAlignment::Stretch);
		Section.HorizontalContentAlignment(Xaml::HorizontalAlignment::Stretch);
		Section.Header(box_value(UiText::HString(Parameters.front().Field.Module)));
		Section.IsExpanded(true);
		Section.Content(Group);
		Content.Children().Append(Section);
	}

	if (Groups.empty())
	{
		Content.Children().Append(UiLayout::Label(Tr("Parameters.Empty")));
	}

	return UiLayout::Scroll(Content);
}

std::vector<ParameterInfo> EditorWindow::BuildParameterFields(Vehicle const& Vehicle)
{
	UiPerformance::Scope DataTiming = Performance.Measure("Parameters.BuildData", Vehicle.Name);
	return ParameterRules->Build(VehicleData, Vehicle, Preferences.Chinese);
}

Grid EditorWindow::BuildParameterPage()
{
	UiPerformance::Scope Timing =
		Performance.Measure("Parameters.BuildPage", GameCatalog.GetVehicles().at(ActiveVehicle).Name);
	ParameterBindings.clear();
	uint64_t Generation = ++ParameterGeneration;
	Controls::Grid Page = UiLayout::Rows({UiLayout::Auto(), UiLayout::Star()});
	Vehicle const Vehicle = GameCatalog.GetVehicles().at(ActiveVehicle);
	Controls::Grid Header = UiLayout::Rows({UiLayout::Auto(), UiLayout::Auto()});
	Header.RowSpacing(6);
	Controls::TextBlock Details = UiLayout::Label(Tr("Parameters.Immediate"), 12);
	Header.Children().Append(Details);
	Controls::Grid Options =
		UiLayout::Columns({UiLayout::Auto(), UiLayout::Pixels(140), UiLayout::Star(), UiLayout::Auto()});
	Controls::TextBlock CurrencyLabel = UiLayout::Label(Tr("Parameters.Currency"), 13);
	CurrencyLabel.VerticalAlignment(Xaml::VerticalAlignment::Center);
	Options.Children().Append(CurrencyLabel);

	try
	{
		Controls::ComboBox Currency = UiLayout::Combo({Tr("Currency.Credits"), Tr("Currency.Gold")},
													  VehicleData.PriceCurrency(Vehicle) ? 1 : 0);
		Currency.IsEnabled(!WasGameRunning);
		WriteControls.push_back(make_weak(Currency.as<Controls::Control>()));
		Currency.VerticalAlignment(Xaml::VerticalAlignment::Center);

		Currency.SelectionChanged(
			std::bind(&EditorWindow::OnPriceChoiceChanged, this, Vehicle, std::placeholders::_1));

		Grid::SetColumn(Currency, 1);
		Options.Children().Append(Currency);
	}
	catch (std::exception const&)
	{
		Controls::TextBlock NoPrice = UiLayout::Label(Tr("Parameters.NoPrice"), 12);
		Grid::SetColumn(NoPrice, 1);
		Options.Children().Append(NoPrice);
	}

	::Vehicle const* Base = GameCatalog.ModeBase(Vehicle);
	::Vehicle const& Subject = Base ? *Base : Vehicle;
	Section const* Metadata =
		Subject.ListPath.empty()
			? nullptr
			: VehicleData.Document(Subject.ListPath).Current.GetRoot().Child(Subject.Model);
	VehicleCategory Acquisition = ParameterRules->Classify(Vehicle, Metadata, &GameCatalog);
	std::string AvailabilityKey = "Availability." + Acquisition.Availability;
	Controls::TextBlock Availability = UiLayout::Label(Tr(AvailabilityKey.c_str()), 12);
	Availability.VerticalAlignment(Xaml::VerticalAlignment::Center);
	if (!Acquisition.Source.empty())
	{
		Controls::ToolTipService::SetToolTip(Availability, box_value(UiText::HString(Acquisition.Source)));
	}

	Grid::SetColumn(Availability, 2);
	Options.Children().Append(Availability);
	Controls::Button Reset =
		Button("Vehicle.ResetSelected", std::bind_front(&EditorWindow::ResetCurrentVehicle, this));
	Reset.VerticalAlignment(Xaml::VerticalAlignment::Center);
	Grid::SetColumn(Reset, 3);
	Options.Children().Append(Reset);
	Grid::SetRow(Options, 1);
	Header.Children().Append(Options);
	Page.Children().Append(Header);

	std::shared_ptr<std::vector<ParameterInfo>> Fields =
		std::make_shared<std::vector<ParameterInfo>>(BuildParameterFields(Vehicle));

	Pivot Categories;

	for (char const* Key : {"vehicle", "gun", "chassis", "engine", "turret", "shell"})
	{
		PivotItem Item;
		std::string TitleKey = "Category." + std::string(Key);
		Item.Header(box_value(Tr(TitleKey.c_str())));
		Categories.Items().Append(Item);
	}

	Categories.SelectedIndex(CurrentParameterCategory);

	Categories.SelectionChanged(std::bind(&EditorWindow::OnParameterCategoryChanged, this, Fields, Vehicle,
										  Generation, std::placeholders::_1));

	PopulateParameterCategory(Fields, Vehicle, Generation, Categories);
	Grid::SetRow(Categories, 1);
	Page.Children().Append(Categories);

	return Page;
}

bool EditorWindow::CommitParameterEdit(Controls::TextBlock const& Error, Vehicle const& Vehicle,
									   ParameterInfo const& Info, uint64_t Generation,
									   Controls::TextBox const& Input)
{
	if (Generation != ParameterGeneration || CurrentPage != 0 || CurrentVehicleTab != 0)
	{
		return true;
	}

	UiPerformance::Scope EditTiming = Performance.Measure("Parameters.Edit", Info.Field.DisplayPath);

	try
	{
		VehicleValue const& Field = Info.Field;
		std::string Current =
			VehicleWorkspace::Resolve(VehicleData.Document(Field.Document).Current, Field.Address).Value;
		std::string Display = UiText::String(Input.Text());

		if (ParameterDefinitions::DisplayValue(Info, Current) == Display)
		{
			Error.Text(L"");
			Error.Visibility(Xaml::Visibility::Collapsed);
			return true;
		}

		std::string Stored = ParameterDefinitions::StoredValue(Info, Display, Current);
		if (Stored != Current)
		{
			VehicleData.Edit(Vehicle, Field.Document, Field.Address, Stored);
		}

		Error.Text(L"");
		Error.Visibility(Xaml::Visibility::Collapsed);
		std::string Updated =
			VehicleWorkspace::Resolve(VehicleData.Document(Field.Document).Current, Field.Address).Value;

		for (EditorWindow::ParameterBinding const& Binding : ParameterBindings)
		{
			if (Binding.Input != Input && Binding.Info.Field.Document == Field.Document &&
				Binding.Info.Field.Address == Field.Address)
			{
				Binding.Input.Text(
					UiText::HString(ParameterDefinitions::DisplayValue(Binding.Info, Updated)));
			}

		}

		if (Field.Document == Vehicle.ListPath)
		{
			RefreshVehicles();
		}

		SetStatus(Tr("Vehicle.Cached"));

		return true;
	}
	catch (std::exception const& Failure)
	{
		Error.Text(UiText::HString(Failure.what()));
		Error.Visibility(Xaml::Visibility::Visible);
		return false;
	}
}

void EditorWindow::OnParameterCategoryChanged(std::shared_ptr<std::vector<ParameterInfo>> const& Fields,
											  Vehicle const& Vehicle, uint64_t Generation,
											  IInspectable const& Sender)
{
	if (Sender.as<Pivot>().SelectedIndex() == CurrentParameterCategory)
	{
		return;
	}

	FlushTextEdits();
	PopulateParameterCategory(Fields, Vehicle, Generation, Sender.as<Pivot>());
}

void EditorWindow::OnPriceChoiceChanged(Vehicle const& Vehicle, IInspectable const& Sender)
{
	Controls::ComboBox Currency = Sender.as<ComboBox>();

	Run(std::bind_front(&EditorWindow::ApplyPriceChoice, this, std::cref(Currency), std::cref(Vehicle)));
}

void EditorWindow::PopulateParameterCategory(std::shared_ptr<std::vector<ParameterInfo>> const& Fields,
											 Vehicle const& Vehicle, uint64_t Generation,
											 Controls::Pivot const& Tabs)
{
	if (Generation != ParameterGeneration)
	{
		return;
	}

	static char const* Keys[] = {"vehicle", "gun", "chassis", "engine", "turret", "shell"};
	int32_t Index = Tabs.SelectedIndex();
	if (Index < 0 || Index >= 6)
	{
		return;
	}

	CurrentParameterCategory = Index;
	Controls::PivotItem Item = Tabs.Items().GetAt(Index).as<PivotItem>();
	if (!Item.Content())
	{
		Item.Content(BuildParameterCategory(*Fields, Vehicle, Keys[Index], Generation));
	}
}
