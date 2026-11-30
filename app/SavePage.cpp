#include "EditorWindow.h"
#include "VehicleFactory.h"

using Controls::Button;
using Controls::CheckBox;
using Controls::Grid;
using Controls::ListView;
using Controls::ListViewSelectionMode;
using Controls::Pivot;
using Controls::PivotItem;
using Controls::TextBox;
using winrt::box_value;
using winrt::fire_and_forget;
using winrt::hstring;
using winrt::resume_background;

static bool GarageEntryComesBefore(std::unordered_map<uint32_t, size_t> const& Ranks, OwnedVehicle const& A,
								   OwnedVehicle const& B)
{
	size_t RankA = Ranks.contains(A.TypeCd) ? Ranks.at(A.TypeCd) : SIZE_MAX;
	size_t RankB = Ranks.contains(B.TypeCd) ? Ranks.at(B.TypeCd) : SIZE_MAX;
	return RankA != RankB ? RankA < RankB : A.InventoryId < B.InventoryId;
}

static void RemoveGarageEntries(std::vector<SaveIssue> const& Plan, SaveGame& Save)
{
	for (SaveIssue const& Item : Plan)
	{
		Save.RemoveVehicleEntry(Item.InventoryKey);
	}
}

static void WriteAccountCurrency(std::map<std::string, int64_t> const& Values, SaveGame& Save)
{
	for (const std::pair<std::string const, long long>& Pair : Values)
	{
		const std::string& Key = Pair.first;
		long const long& Value = Pair.second;

		Save.SetCurrency(Key, Value);
	}
}

void EditorWindow::ActivateSaveTab(int Index)
{
	if (!SaveTabs || Index < 0 || Index >= 4)
	{
		return;
	}

	CurrentSaveTab = Index;
	UiPerformance::Scope Timing = Performance.Measure("Save.ActivateTab", std::to_string(Index));
	Controls::PivotItem Item = SaveTabs.Items().GetAt(Index).as<PivotItem>();

	if (!Item.Content())
	{
		if (Index == 0)
		{
			Item.Content(BuildInventoryTab());
		}
		else if (Index == 1)
		{
			Item.Content(BuildAddTab());
		}
		else if (Index == 2)
		{
			Item.Content(BuildCrewTab());
		}
		else
		{
			Item.Content(BuildSaveFieldsTab());
		}

	}

	if (!SaveTabDirty[Index])
	{
		return;
	}

	if (Index == 0)
	{
		RefreshGarage();
	}
	else if (Index == 1)
	{
		RefreshAdd();
	}
	else if (Index == 2)
	{
		RefreshCrew();
	}
	else
	{
		RefreshSaveFields();
	}

	SaveTabDirty[Index] = false;
}

void EditorWindow::ActivateSelectedSaveTab()
{
	ActivateSaveTab(SaveTabs.SelectedIndex());
}

void EditorWindow::ApplyAccountCurrency()
{
	std::map<std::string, int64_t> Values;
	for (const std::pair<std::string const, Controls::TextBox>& Pair : CurrencyInputs)
	{
		const std::string& Key = Pair.first;
		const Controls::TextBox& Input = Pair.second;

		if (Input.IsEnabled())
		{
			Values[Key] = UiText::NonnegativeInteger(Input.Text());
		}

	}

	SaveData.Execute("Edit account values", std::bind_front(WriteAccountCurrency, std::cref(Values)));

	RefreshSave();
}

Grid EditorWindow::BuildSavePage()
{
	UiPerformance::Scope Timing = Performance.Measure("Save.BuildPage");
	Controls::Grid Page =
		UiLayout::Rows({UiLayout::Auto(), UiLayout::Auto(), UiLayout::Auto(), UiLayout::Star()});
	Page.Margin({12, 4, 0, 0});
	Controls::StackPanel Toolbar = UiLayout::Stack(true, 6);
	Toolbar.Children().Append(
		Button("Save.LocateActiveSave", std::bind_front(&EditorWindow::LoadSave, this, true)));
	Toolbar.Children().Append(Button("Save.Open", std::bind_front(&EditorWindow::LoadSave, this, false)));
	Toolbar.Children().Append(Button("Save.Save", std::bind_front(&EditorWindow::WriteSave, this, false)));
	Toolbar.Children().Append(Button("Save.SaveAs", std::bind_front(&EditorWindow::WriteSave, this, true)));
	Toolbar.Children().Append(Button("Save.CloseSave", std::bind_front(&EditorWindow::CloseSave, this)));
	Controls::ScrollViewer ToolbarScroll = UiLayout::Scroll(Toolbar);
	ToolbarScroll.HorizontalScrollBarVisibility(Controls::ScrollBarVisibility::Auto);
	ToolbarScroll.HorizontalScrollMode(Controls::ScrollMode::Enabled);
	Page.Children().Append(ToolbarScroll);
	SavePath = UiLayout::Label(L"", 12);
	SavePath.IsTextSelectionEnabled(true);
	Grid::SetRow(SavePath, 1);
	Page.Children().Append(SavePath);
	Controls::StackPanel Wallet = UiLayout::Stack(false, 6);
	Controls::StackPanel WalletFields = UiLayout::Stack(true, 8);
	CurrencyInputs.clear();

	struct CurrencyField
	{
		char const* Key;
		char const* TextKey;
	};

	for (CurrencyField const& Field : {CurrencyField{"credits", "Save.Currency.credits"},
									   {"gold", "Save.Currency.gold"},
									   {"crystal", "Save.Currency.crystal"},
									   {"freeXP", "Save.Currency.freeXP"},
									   {"equipCoin", "Save.Currency.equipCoin"},
									   {"bpcoin", "Save.Currency.bpcoin"},
									   {"slots", "Save.Currency.slots"}})
	{
		TextBox Input;
		Input.Header(box_value(Tr(Field.TextKey)));
		Input.Width(135);
		CurrencyInputs.emplace(Field.Key, Input);
		WalletFields.Children().Append(Input);
	}

	Controls::ScrollViewer WalletScroll = UiLayout::Scroll(WalletFields);
	WalletScroll.HorizontalScrollBarVisibility(Controls::ScrollBarVisibility::Auto);
	WalletScroll.HorizontalScrollMode(Controls::ScrollMode::Enabled);
	Wallet.Children().Append(WalletScroll);

	Wallet.Children().Append(
		Button("Save.UpdateAccountValues", std::bind_front(&EditorWindow::ApplyAccountCurrency, this)));

	Grid::SetRow(Wallet, 2);
	Page.Children().Append(Wallet);
	SaveTabs = Pivot();

	for (char const* Key : {"Save.Garage", "Save.AddVehicles", "Barracks.Title", "Save.AllSaveFields"})
	{
		PivotItem Item;
		Item.Header(box_value(Tr(Key)));
		SaveTabs.Items().Append(Item);
	}

	SaveTabs.SelectedIndex(CurrentSaveTab);

	SaveTabs.SelectionChanged(std::bind(&EditorWindow::OnSaveTabChanged, this));

	Grid::SetRow(SaveTabs, 3);
	Page.Children().Append(SaveTabs);
	RefreshSave();

	return Page;
}

fire_and_forget EditorWindow::CloseSave()
{
	std::shared_ptr<EditorWindow> Lifetime = shared_from_this();

	try
	{
		if (SaveData.GetAccount().IsDirty() &&
			!(co_await Confirm(Tr("Save.CloseSave"), Tr("Save.DiscardUnsavedAccountChangesAndClose"))))
		{
			co_return;
		}

		SaveData.Close();
		RefreshSave();
	}
	catch (...)
	{
		Run(RethrowCurrentException);
	}
}

fire_and_forget EditorWindow::LoadSave(bool Locate)
{
	std::shared_ptr<EditorWindow> Lifetime = shared_from_this();
	if (Working)
	{
		co_return;
	}

	try
	{
		if (SaveData.GetAccount().IsDirty() &&
			!(co_await Confirm(Tr("Save.UnsavedChanges"),
							   Tr("Save.OpeningAFileDiscardsUnsavedChangesContinue"))))
		{
			co_return;
		}

		FileSystem::path Path = Locate ? UiFiles::DefaultSavePath()
									   : UiFiles::PickFile(Window, false, L"Save folder", L"*", L"", true);
		if (Path.empty())
		{
			co_return;
		}

		if (!Locate)
		{
			Path = UiFiles::SavePathInFolder(Path);
		}

		co_await OpenSavePath(Path);
		if (CloseRequested)
		{
			RequestClose();
		}

	}
	catch (...)
	{
		SetWorking(false);
		Run(RethrowCurrentException);
	}
}

void EditorWindow::OnSaveTabChanged()
{
	if (SaveTabs.SelectedIndex() != CurrentSaveTab)
	{
		Run(std::bind_front(&EditorWindow::ActivateSelectedSaveTab, this));
	}
}

void EditorWindow::RefreshSave()
{
	if (!SavePath)
	{
		return;
	}

	SaveGame const& Save = SaveData.GetAccount();
	SavePath.Text(Save.GetRoot()
					  ? UiText::HString(FileIO::PathUtf8(Save.GetPath())) + (Save.IsDirty() ? L" *" : L"")
					  : Tr("Save.NoSaveOpen"));

	for (const std::pair<std::string const, Controls::TextBox>& Pair : CurrencyInputs)
	{
		const std::string& Key = Pair.first;
		const Controls::TextBox& Input = Pair.second;

		Input.Text(UiText::HString(std::to_string(Save.Currency(Key))));
		Input.IsEnabled(bool(Save.GetRoot()) &&
						(!Save.IsLegacyJson() || (Key != "equipCoin" && Key != "bpcoin")));
	}

	// Hidden lists refresh later; their old selections must never target a new account or batch.
	for (Controls::ListView const& List : {GarageList, AddList, OwnedCrewList, RecruitList, SaveFieldList})
	{
		if (List)
		{
			if (List.SelectionMode() == ListViewSelectionMode::Single)
			{
				List.SelectedIndex(-1);
			}
			else
			{
				List.SelectedItems().Clear();
			}

		}

	}

	SaveTabDirty.fill(true);
	ActivateSaveTab(CurrentSaveTab);
}

void EditorWindow::WriteSave(bool SaveAs)
{
	if (!SaveData.GetAccount().GetRoot())
	{
		throw std::runtime_error("Open an account save first");
	}

	FileSystem::path Target =
		SaveAs
			? UiFiles::PickFile(Window, true, L"OffHangar account", L"*.dat;*.json",
								SaveData.GetAccount().IsLegacyJson() ? L"garage_state.json" : L"account.dat")
			: SaveData.GetAccount().GetPath();
	if (Target.empty())
	{
		return;
	}

	FileSystem::path Backup = SaveData.GetAccount().Save(Target);
	RefreshSave();
	SetStatus(Tr("Save.SaveWritten") +
			  (Backup.empty() ? L"" : L" · " + UiText::HString(FileIO::PathUtf8(Backup))));
	Log("Saved account to " + FileIO::PathUtf8(Target));
}

fire_and_forget EditorWindow::AddSelected()
{
	std::shared_ptr<EditorWindow> Lifetime = shared_from_this();

	try
	{
		std::vector<size_t> Rows = SelectedIndices(AddList);
		std::vector<size_t> Vehicles;
		std::set<uint32_t> Owned;
		for (OwnedVehicle const& Item : SaveData.GetAccount().Inventory(GameCatalog))
		{
			Owned.insert(Item.TypeCd);
		}

		std::string Preview;
		size_t Skipped = 0;

		for (unsigned long long Row : Rows)
		{
			unsigned long long Index = AddRows.at(Row);
			Vehicle const& Vehicle = GameCatalog.GetVehicles()[Index];

			if (Owned.contains(Vehicle.TypeCd) || !Vehicle.Enabled || !Vehicle.Listed || Vehicle.Conflict ||
				!Vehicle.TypeCd || (Vehicle.DefinitionPath.empty() && Vehicle.StockDescriptor.empty()))
			{
				++Skipped;
				continue;
			}

			Vehicles.push_back(Index);
			Owned.insert(Vehicle.TypeCd);
			Preview += Vehicle.DisplayName + " · " + Vehicle.Name + "\n";
		}

		if (Skipped)
		{
			Preview += UiText::String(Tr("Save.SkippedOwnedUnregisteredOrConflictingVehicles")) +
					   std::to_string(Skipped) + "\n";
		}

		if (Vehicles.empty())
		{
			Message(Tr("Save.AddVehiclesPreview"), UiText::HString(Preview));
			co_return;
		}

		bool WithCrew = AddWithCrew.IsChecked().Value();
		if (!(co_await Confirm(Tr("Save.AddVehiclesPreview"), UiText::HString(Preview))))
		{
			co_return;
		}

		Working = true;
		CancelWork = false;
		Busy.IsActive(true);
		Navigation.IsEnabled(false);
		winrt::apartment_context UiThread;
		winrt::Microsoft::UI::Dispatching::DispatcherQueue Queue = Root.DispatcherQueue();
		std::exception_ptr Failure;
		co_await resume_background();

		try
		{
			SaveData.Execute("Add vehicles",
							 std::bind_front(&EditorWindow::AddVehiclesToAccount, this, std::cref(Vehicles),
											 WithCrew, std::cref(Lifetime), std::cref(Queue)));
		}
		catch (...)
		{
			Failure = std::current_exception();
		}

		co_await UiThread;
		Working = false;
		Busy.IsActive(false);
		Navigation.IsEnabled(true);
		if (Failure)
		{
			std::rethrow_exception(Failure);
		}

		RefreshSave();
		SetStatus(Tr("Save.VehiclesAddedToTheOpenAccountNotSaved"));
	}
	catch (...)
	{
		Run(RethrowCurrentException);
	}
}

void EditorWindow::AddVehiclesToAccount(std::vector<size_t> const& Vehicles, bool WithCrew,
										std::shared_ptr<EditorWindow> const& Lifetime,
										winrt::Microsoft::UI::Dispatching::DispatcherQueue const& Queue,
										SaveGame& Save)
{
	size_t Completed = 0;
	VehicleFactory Factory(GameCatalog);

	for (unsigned long long Index : Vehicles)
	{
		if (CancelWork)
		{
			throw std::runtime_error("Cancelled");
		}

		Save.AddVehicle(GameCatalog.GetVehicles()[Index], GameCatalog, WithCrew, &CrewNames, &Factory);
		std::string Progress = std::to_string(++Completed) + " / " + std::to_string(Vehicles.size());
		Queue.TryEnqueue(std::bind_front(&EditorWindow::ShowVehicleAdditionProgress, Lifetime, Progress));
	}

	if (CancelWork)
	{
		throw std::runtime_error("Cancelled");
	}
}

void EditorWindow::ApplySelectedVehicleExperience()
{
	int64_t Amount = UiText::NonnegativeInteger(XpValue.Text());
	std::vector<size_t> Selection = SelectedIndices(GarageList);

	SaveData.Execute("Edit vehicle XP", std::bind_front(&EditorWindow::WriteVehicleExperience, this,
														std::cref(Selection), Amount));

	RefreshSave();
}

Grid EditorWindow::BuildAddTab()
{
	Controls::Grid Page = UiLayout::Rows({UiLayout::Auto(), UiLayout::Star(), UiLayout::Auto()});
	Controls::Grid Filters = VehicleFilterControls::Build(
		Preferences.Chinese, AddFilters,
		std::bind_front(&EditorWindow::RunAction, this, &EditorWindow::RefreshAdd));
	Page.Children().Append(Filters);
	AddList = ListView();
	AddList.SelectionMode(ListViewSelectionMode::Multiple);
	Grid::SetRow(AddList, 1);
	Page.Children().Append(AddList);
	Controls::StackPanel Actions = UiLayout::Stack(true, 12);
	AddWithCrew = CheckBox();
	AddWithCrew.Content(box_value(Tr("Save.IncludeCrew")));
	AddWithCrew.IsChecked(true);
	Actions.Children().Append(AddWithCrew);
	Actions.Children().Append(
		Button("Save.SelectFiltered", std::bind_front(&EditorWindow::SelectFilteredVehicles, this)));
	Actions.Children().Append(
		Button("Save.AddSelectedVehicles", std::bind_front(&EditorWindow::AddSelected, this)));
	Grid::SetRow(Actions, 2);
	Page.Children().Append(Actions);

	return Page;
}

Grid EditorWindow::BuildInventoryTab()
{
	Controls::Grid Page =
		UiLayout::Rows({UiLayout::Auto(), UiLayout::Star(), UiLayout::Auto(), UiLayout::Auto()});
	Controls::Grid Filters = VehicleFilterControls::Build(
		Preferences.Chinese, GarageFilters,
		std::bind_front(&EditorWindow::RunAction, this, &EditorWindow::RefreshGarage));
	Page.Children().Append(Filters);
	GarageList = ListView();
	GarageList.SelectionMode(ListViewSelectionMode::Extended);
	Grid::SetRow(GarageList, 1);
	Page.Children().Append(GarageList);
	Controls::StackPanel Actions = UiLayout::Stack(true, 6);
	Actions.Children().Append(
		Button("Save.DeleteSelected", std::bind_front(&EditorWindow::DeleteSelected, this)));
	XpValue = TextBox();
	XpValue.Width(140);
	XpValue.PlaceholderText(Tr("Save.VehicleXp"));
	Actions.Children().Append(XpValue);

	Actions.Children().Append(
		Button("Save.UpdateVehicleXp", std::bind_front(&EditorWindow::ApplySelectedVehicleExperience, this)));

	Grid::SetRow(Actions, 2);
	Page.Children().Append(Actions);
	Controls::StackPanel CleanupActions = UiLayout::Stack(true, 6);
	CleanupActions.Children().Append(Button(
		"Save.DeleteUnavailable", std::bind_front(&EditorWindow::Cleanup, this, CleanupKind::Unavailable)));
	CleanupActions.Children().Append(
		Button("Save.DeleteInvalid", std::bind_front(&EditorWindow::Cleanup, this, CleanupKind::Invalid)));
	Grid::SetRow(CleanupActions, 3);
	Page.Children().Append(CleanupActions);

	GarageList.SelectionChanged(std::bind(&EditorWindow::OnGarageSelectionChanged, this));

	return Page;
}

fire_and_forget EditorWindow::Cleanup(CleanupKind Kind)
{
	std::shared_ptr<EditorWindow> Lifetime = shared_from_this();

	try
	{
		std::vector<SaveIssue> Plan = SaveData.PreviewCleanup(GameCatalog, Kind, *ParameterRules);

		if (Plan.empty())
		{
			Message(Tr("Save.CleanupPreview"), Tr("Save.NoMatchingVehicles"));
			co_return;
		}

		if (!(co_await Confirm(Tr("Save.CleanupPreviewDeleteTheseVehicles"), DeletionPreview(Plan))))
		{
			co_return;
		}

		SaveData.Execute("Clean garage", std::bind_front(RemoveGarageEntries, std::cref(Plan)));

		RefreshSave();
	}
	catch (...)
	{
		Run(RethrowCurrentException);
	}
}

fire_and_forget EditorWindow::DeleteSelected()
{
	std::shared_ptr<EditorWindow> Lifetime = shared_from_this();

	try
	{
		std::vector<SaveIssue> Plan;
		for (unsigned long long Index : SelectedIndices(GarageList))
		{
			Plan.push_back(SaveSession::DescribeDeletion(GarageRows.at(Index)));
		}

		if (Plan.empty())
		{
			co_return;
		}

		if (!(co_await Confirm(Tr("Save.DeleteVehicles"), DeletionPreview(Plan))))
		{
			co_return;
		}

		SaveData.Execute("Delete garage vehicles", std::bind_front(RemoveGarageEntries, std::cref(Plan)));

		RefreshSave();
	}
	catch (...)
	{
		Run(RethrowCurrentException);
	}
}

hstring EditorWindow::DeletionPreview(std::vector<SaveIssue> const& Plan) const
{
	std::string Text = UiText::String(Tr(SaveData.GetAccount().IsLegacyJson() ? "Save.DeleteLegacyData"
																			  : "Save.DeleteVehicleData")) +
					   "\n\n";

	for (SaveIssue const& Item : Plan)
	{
		Text += Item.VehicleName + "\n" + UiText::String(Tr("Save.InventoryId")) + ": " +
				(Item.InventoryKey ? Item.InventoryKey->Display() : std::to_string(Item.InventoryId)) +
				" · typeCd: " + std::to_string(Item.TypeCd) + "\n";
		if (!Item.Reason.empty())
		{
			Text += UiText::String(Tr(("Save.Reason." + Item.Reason).c_str())) + "\n";
		}

		for (std::string const& Field : Item.DataFields)
		{
			Text += "  " + Field + "\n";
		}

		if (!Item.CrewIds.empty())
		{
			Text += UiText::String(Tr("Save.MovedCrewIds"));
			for (long long Id : Item.CrewIds)
			{
				Text += " " + std::to_string(Id);
			}

			Text += "\n";
		}

		Text += "\n";
	}

	return UiText::HString(Text);
}

void EditorWindow::EnsureGarageInventory()
{
	if (InventoryRevision == SaveData.Revision())
	{
		return;
	}

	GarageInventory = SaveData.GetAccount().Inventory(GameCatalog);
	InventoryRevision = SaveData.Revision();
}

void EditorWindow::OnGarageSelectionChanged()
{
	Run(std::bind_front(&EditorWindow::ShowSelectedVehicleExperience, this));
}

void EditorWindow::RefreshAdd()
{
	UiPerformance::Scope Timing = Performance.Measure("Save.RefreshAdd");
	if (!AddList)
	{
		return;
	}

	EnsureVehicleListings();
	EnsureGarageInventory();
	AddRows = VehicleListings.Select(VehicleFilterControls::Read(AddFilters));
	std::set<uint32_t> Owned;
	for (OwnedVehicle const& Item : GarageInventory)
	{
		Owned.insert(Item.TypeCd);
	}

	std::vector<hstring> Labels;
	Labels.reserve(AddRows.size());

	for (unsigned long long Index : AddRows)
	{
		Vehicle const& Vehicle = GameCatalog.GetVehicles()[Index];
		Labels.push_back(UiText::HString(Vehicle.DisplayName + " · " +
										 std::to_string(VehicleListings.At(Index).Tier) +
										 (Owned.contains(Vehicle.TypeCd) ? " ✓" : "") + "\n" + Vehicle.Name));
	}

	UiLayout::SetListRows(AddList, Labels);
}

void EditorWindow::RefreshGarage()
{
	UiPerformance::Scope Timing = Performance.Measure("Save.RefreshGarage");
	if (!GarageList)
	{
		return;
	}

	EnsureVehicleListings();
	EnsureGarageInventory();
	VehicleFilter Filter = VehicleFilterControls::Read(GarageFilters);
	std::string Query = Filter.Search;
	Filter.Search.clear();
	std::vector<size_t> Ordered = VehicleListings.Select(Filter);
	std::unordered_map<uint32_t, size_t> Ranks;
	for (size_t Rank = 0; Rank < Ordered.size(); ++Rank)
	{
		Ranks.try_emplace(GameCatalog.GetVehicles()[Ordered[Rank]].TypeCd, Rank);
	}

	GarageRows.clear();

	for (OwnedVehicle const& Owned : GarageInventory)
	{
		Vehicle const* Vehicle = GameCatalog.ByCd(Owned.TypeCd);
		if (Vehicle ? !Ranks.contains(Owned.TypeCd)
					: (Filter.Kind != "unavailable" || Filter.Nation >= 0 || Filter.Tier || Filter.Class))
		{
			continue;
		}

		if (!Query.empty() &&
			TextUtils::Lower(
				Owned.Name + " " + Owned.Display + " " + std::to_string(Owned.InventoryId) + " " +
				std::to_string(Owned.TypeCd) + " " +
				(Vehicle ? VehicleListings.At(size_t(Vehicle - GameCatalog.GetVehicles().data())).Search
						 : ""))
					.find(Query) == std::string::npos)
		{
			continue;
		}

		GarageRows.push_back(Owned);
	}

	std::stable_sort(GarageRows.begin(), GarageRows.end(),
					 std::bind_front(GarageEntryComesBefore, std::cref(Ranks)));

	std::vector<hstring> Labels;
	Labels.reserve(GarageRows.size());

	for (OwnedVehicle const& Owned : GarageRows)
	{
		Vehicle const* Vehicle = GameCatalog.ByCd(Owned.TypeCd);
		int Tier = Vehicle ? VehicleListings.At(size_t(Vehicle - GameCatalog.GetVehicles().data())).Tier : 0;
		Labels.push_back(UiText::HString(std::to_string(Owned.InventoryId) + " · " + Owned.Display + " · " +
										 std::to_string(Tier) + "\n" + Owned.Name));
	}

	UiLayout::SetListRows(GarageList, Labels);
}

std::set<int64_t> EditorWindow::SelectedGarage() const
{
	std::set<int64_t> Result;
	for (unsigned long long Index : SelectedIndices(GarageList))
	{
		Result.insert(GarageRows.at(Index).InventoryId);
	}

	return Result;
}

void EditorWindow::SelectFilteredVehicles()
{
	AddList.SelectAll();
}

void EditorWindow::ShowSelectedVehicleExperience()
{
	int32_t Index = GarageList.SelectedIndex();
	if (Index >= 0 && size_t(Index) < GarageRows.size())
	{
		XpValue.Text(
			UiText::HString(std::to_string(SaveData.GetAccount().VehicleXp(GarageRows[Index].TypeCd))));
	}
}

void EditorWindow::ShowVehicleAdditionProgress(std::string const& Progress)
{
	SetStatus(UiText::HString(Progress));
}

void EditorWindow::WriteVehicleExperience(std::vector<size_t> const& Selection, int64_t Amount,
										  SaveGame& Save)
{
	for (unsigned long long Index : Selection)
	{
		Save.SetVehicleXp(GarageRows.at(Index).TypeCd, Amount);
	}
}

void EditorWindow::ApplySaveFieldValue()
{
	int32_t Index = SaveFieldList.SelectedIndex();
	if (Index < 0)
	{
		return;
	}

	SaveProperty Field = SaveFields.at(Index);
	std::string Input = UiText::String(SaveFieldValue.Text());
	SaveData.Execute("Edit save field", std::bind(&SaveGame::EditProperty, std::placeholders::_1,
												  std::cref(Field.Address), std::cref(Input)));
	RefreshSave();
}

Grid EditorWindow::BuildSaveFieldsTab()
{
	Controls::Grid Page = UiLayout::Rows({UiLayout::Auto(), UiLayout::Star(), UiLayout::Auto()});
	SaveFieldSearch = TextBox();
	SaveFieldSearch.PlaceholderText(Tr("Save.SearchAllSaveFieldPaths"));
	Page.Children().Append(SaveFieldSearch);
	SaveFieldList = ListView();
	Grid::SetRow(SaveFieldList, 1);
	Page.Children().Append(SaveFieldList);
	Controls::Grid Actions = UiLayout::Columns({UiLayout::Star(), UiLayout::Auto()});
	SaveFieldValue = TextBox();
	Actions.Children().Append(SaveFieldValue);

	Controls::Button Update =
		Button("Save.UpdateField", std::bind_front(&EditorWindow::ApplySaveFieldValue, this));

	Grid::SetColumn(Update, 1);
	Actions.Children().Append(Update);
	Grid::SetRow(Actions, 2);
	Page.Children().Append(Actions);
	SaveFieldSearch.TextChanged(std::bind(&EditorWindow::RunAction, this, &EditorWindow::RefreshSaveFields));

	SaveFieldList.SelectionChanged(std::bind(&EditorWindow::OnSaveFieldSelectionChanged, this));

	return Page;
}

void EditorWindow::OnSaveFieldSelectionChanged()
{
	Run(std::bind_front(&EditorWindow::ShowSelectedSaveField, this));
}

void EditorWindow::RefreshSaveFields()
{
	UiPerformance::Scope Timing = Performance.Measure("Save.RefreshFields");
	if (!SaveFieldList)
	{
		return;
	}

	SaveFields = SaveData.GetAccount().Properties(UiText::String(SaveFieldSearch.Text()));
	std::vector<hstring> Labels;
	Labels.reserve(SaveFields.size());
	for (SaveProperty const& Field : SaveFields)
	{
		Labels.push_back(UiText::HString(Field.Path + "   =   " + Field.CurrentValue->Display()));
	}

	UiLayout::SetListRows(SaveFieldList, Labels);
}

void EditorWindow::ShowSelectedSaveField()
{
	int32_t Index = SaveFieldList.SelectedIndex();
	if (Index < 0 || size_t(Index) >= SaveFields.size())
	{
		return;
	}

	ValuePtr Value = SaveFields[Index].CurrentValue;
	SaveFieldValue.Text(UiText::HString(Value->Display()));
	SaveFieldValue.IsReadOnly(!Value->ScalarEditable());
}
