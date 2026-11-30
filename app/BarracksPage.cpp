#include "EditorWindow.h"
#include <set>

using Controls::Button;
using Controls::ComboBox;
using Controls::ComboBoxItem;
using Controls::ContentDialog;
using Controls::ContentDialogResult;
using Controls::Grid;
using Controls::ListView;
using Controls::Pivot;
using Controls::PivotItem;
using Controls::TextBox;
using winrt::box_value;
using winrt::fire_and_forget;
using winrt::hstring;

static int FilterRole(ComboBox const& Filter)
{
	static int const Roles[] = {0, 1, 4, 3, 5, 2};
	return Roles[std::clamp(Filter.SelectedIndex(), 0, 5)];
}

static std::vector<hstring> Nations()
{
	return {L"ussr",  L"germany", L"usa",	 L"china",	L"france", L"uk",
			L"japan", L"czech",	  L"sweden", L"poland", L"italy"};
}

static ComboBoxItem ThemeOption(hstring const& Text)
{
	// Native aliases can share a caption. Give each item reference identity so
	// WinUI automation never treats equal boxed strings as the same sibling.
	ComboBoxItem Item;
	Item.Content(box_value(Text));
	return Item;
}

struct EditorWindow::RecruitmentForm
{
	ComboBox Nation{nullptr}, Class{nullptr}, Vehicle{nullptr}, Role{nullptr};
	ContentDialog Dialog{nullptr};
	std::vector<int> Nations, Classes, Roles;
	std::vector<size_t> Vehicles;
	bool Updating{};
	RecruitCandidate Candidate;
	std::vector<size_t> EligibleVehicles;
};

static bool ExcludeRecruitmentVehicle(Catalog const& GameCatalog, RecruitCandidate const& Candidate,
									  size_t Index)
{
	Vehicle const& Vehicle = GameCatalog.GetVehicles()[Index];
	return !Vehicle.Listed || !Vehicle.Enabled || Vehicle.Conflict || !Vehicle.TypeCd || Vehicle.Tier < 1 ||
		   Vehicle.Tier > 11 || !Vehicle::ClassFromTags(Vehicle.Tags) || !Candidate.AllowsVehicle(Vehicle) ||
		   !GameCatalog.GetResources().Find(Vehicle.DefinitionPath);
}

void EditorWindow::ApplyCrewExperience()
{
	int32_t Index = OwnedCrewList.SelectedIndex();
	if (Index < 0 || size_t(Index) >= OwnedCrewRows.size())
	{
		return;
	}

	int64_t Amount = UiText::NonnegativeInteger(CrewXp.Text());
	if (Amount > 4000000000ll)
	{
		throw std::runtime_error(UiText::String(Tr("Barracks.ExperienceRange")));
	}

	OwnedCrew Crew = Roster.at(OwnedCrewRows.at(Index));
	SaveData.Execute("Edit crew experience", std::bind(Barracks::SetExperience, std::placeholders::_1,
													   std::cref(Crew), uint32_t(Amount)));
	RefreshSave();
}

Grid EditorWindow::BuildCrewTab()
{
	Controls::Grid Page = UiLayout::Rows({UiLayout::Star()});
	BarracksTabs = Pivot();
	Page.Children().Append(BarracksTabs);
	std::vector<hstring> NationChoices = Nations();
	NationChoices.insert(NationChoices.begin(), Tr("Filter.AllNations"));
	std::vector<hstring> Roles{Tr("Barracks.AllRoles")};
	for (int Role : {1, 4, 3, 5, 2})
	{
		Roles.push_back(CrewRole(Role));
	}

	Controls::Grid Owned =
		UiLayout::Rows({UiLayout::Auto(), UiLayout::Star(), UiLayout::Auto(), UiLayout::Auto()});
	Controls::Grid Filters =
		UiLayout::Columns({UiLayout::Star(), UiLayout::Star(), UiLayout::Star(), UiLayout::Star()});
	OwnedTheme = UiLayout::Combo({Tr("Barracks.AllThemes")});
	OwnedTheme.Header(box_value(Tr("Barracks.Theme")));
	OwnedNation = UiLayout::Combo(NationChoices);
	OwnedNation.Header(box_value(Tr("Barracks.Nation")));
	OwnedClass = UiLayout::Combo(
		{Tr("Filter.AllClasses"), CrewClass(1), CrewClass(2), CrewClass(3), CrewClass(4), CrewClass(5)});
	OwnedClass.Header(box_value(Tr("Barracks.Class")));
	OwnedRole = UiLayout::Combo(Roles);
	OwnedRole.Header(box_value(Tr("Barracks.Role")));
	int Column = 0;

	for (Controls::ComboBox const& Filter : {OwnedTheme, OwnedNation, OwnedClass, OwnedRole})
	{
		Grid::SetColumn(Filter, Column++);
		Filters.Children().Append(Filter);
	}

	Owned.Children().Append(Filters);
	OwnedCrewList = ListView();
	Grid::SetRow(OwnedCrewList, 1);
	Owned.Children().Append(OwnedCrewList);
	Controls::StackPanel Actions = UiLayout::Stack(true, 8);
	Actions.Children().Append(UiLayout::Label(Tr("Barracks.Experience")));
	CrewXp = TextBox();
	CrewXp.Width(190);
	Xaml::Automation::AutomationProperties::SetName(CrewXp, Tr("Barracks.Experience"));
	Actions.Children().Append(CrewXp);

	Actions.Children().Append(
		Button("Barracks.SetExperience", std::bind_front(&EditorWindow::ApplyCrewExperience, this)));

	Actions.Children().Append(
		Button("Barracks.MoveToBarracks", std::bind_front(&EditorWindow::RemoveCrew, this, false)));
	Actions.Children().Append(
		Button("Barracks.RemoveFromAccount", std::bind_front(&EditorWindow::RemoveCrew, this, true)));
	for (Xaml::UIElement const& Action : Actions.Children())
	{
		Action.as<Xaml::FrameworkElement>().VerticalAlignment(Xaml::VerticalAlignment::Center);
	}

	Controls::ScrollViewer ActionScroll = UiLayout::Scroll(Actions);
	ActionScroll.HorizontalScrollBarVisibility(Controls::ScrollBarVisibility::Auto);
	ActionScroll.HorizontalScrollMode(Controls::ScrollMode::Enabled);
	Grid::SetRow(ActionScroll, 2);
	Owned.Children().Append(ActionScroll);
	Controls::TextBlock ExperienceHelp = UiLayout::Label(Tr("Barracks.ExperienceHelp"), 12);
	Grid::SetRow(ExperienceHelp, 3);
	Owned.Children().Append(ExperienceHelp);
	PivotItem OwnedItem;
	OwnedItem.Header(box_value(Tr("Barracks.Owned")));
	OwnedItem.Content(Owned);
	BarracksTabs.Items().Append(OwnedItem);
	Controls::Grid Recruit =
		UiLayout::Rows({UiLayout::Auto(), UiLayout::Star(), UiLayout::Auto(), UiLayout::Auto()});
	Filters = UiLayout::Columns({UiLayout::Star(), UiLayout::Star(), UiLayout::Star()});
	RecruitTheme = UiLayout::Combo({Tr("Barracks.AllThemes")});
	RecruitTheme.Header(box_value(Tr("Barracks.Theme")));
	RecruitNation = UiLayout::Combo(NationChoices);
	RecruitNation.Header(box_value(Tr("Barracks.NationRestriction")));
	RecruitRole = UiLayout::Combo(Roles);
	RecruitRole.Header(box_value(Tr("Barracks.RoleRestriction")));
	Column = 0;

	for (Controls::ComboBox const& Filter : {RecruitTheme, RecruitNation, RecruitRole})
	{
		Grid::SetColumn(Filter, Column++);
		Filters.Children().Append(Filter);
	}

	Recruit.Children().Append(Filters);
	RecruitList = ListView();
	Grid::SetRow(RecruitList, 1);
	Recruit.Children().Append(RecruitList);
	Controls::Button RecruitButton =
		Button("Barracks.Recruit", std::bind_front(&EditorWindow::RecruitSelectedCrew, this));
	Grid::SetRow(RecruitButton, 2);
	Recruit.Children().Append(RecruitButton);
	Controls::TextBlock Help = UiLayout::Label(Tr("Barracks.RecruitHelp"), 12);
	Grid::SetRow(Help, 3);
	Recruit.Children().Append(Help);
	PivotItem RecruitItem;
	RecruitItem.Header(box_value(Tr("Barracks.Pending")));
	RecruitItem.Content(Recruit);
	BarracksTabs.Items().Append(RecruitItem);

	for (Controls::ComboBox const& Filter : {OwnedTheme, OwnedNation, OwnedClass, OwnedRole})
	{
		Filter.SelectionChanged(std::bind(&EditorWindow::OnOwnedCrewFilterChanged, this));
	}

	for (Controls::ComboBox const& Filter : {RecruitTheme, RecruitNation, RecruitRole})
	{
		Filter.SelectionChanged(std::bind(&EditorWindow::OnRecruitFilterChanged, this));
	}

	OwnedCrewList.SelectionChanged(std::bind(&EditorWindow::OnBarracksTabChanged, this));

	return Page;
}

hstring EditorWindow::CrewClass(int Class) const
{
	static char const* Keys[] = {"Barracks.Unknown", "Filter.Light", "Filter.Medium",
								 "Filter.Heavy",	 "Filter.Td",	 "Filter.Spg"};
	return Tr(Keys[Class >= 1 && Class <= 5 ? Class : 0]);
}

hstring EditorWindow::CrewRole(int Role) const
{
	static char const* Keys[] = {"Barracks.Unknown", "Barracks.Commander", "Barracks.Radioman",
								 "Barracks.Driver",	 "Barracks.Gunner",	   "Barracks.Loader"};
	return Tr(Keys[Role >= 1 && Role <= 5 ? Role : 0]);
}

hstring EditorWindow::CrewTheme(std::string const& Theme, std::string const& Text) const
{
	if (Theme == "ordinary")
	{
		return Tr("Barracks.Ordinary");
	}

	if (Theme == "unknown")
	{
		return Tr("Barracks.Unknown");
	}

	if (Theme.starts_with("ny") && Theme.size() >= 4 && std::isdigit(static_cast<unsigned char>(Theme[2])) &&
		std::isdigit(static_cast<unsigned char>(Theme[3])))
	{
		return Tr("Barracks.HolidayOps") +
			   UiText::HString("20" + Theme.substr(2, 2) + (Theme.ends_with("ruby") ? " (RU)" : ""));
	}

	if (Theme == "twitch")
	{
		return L"Twitch / Prime Gaming";
	}

	for (const std::pair<std::string, char const*>& Pair :
		 std::vector<std::pair<std::string, char const*>>{{"girls_und_panzer", "Barracks.GirlsUndPanzer"},
														  {"sabaton", "Barracks.Sabaton"},
														  {"offspring", "Barracks.Offspring"},
														  {"theboys", "Barracks.TheBoys"},
														  {"wt", "Barracks.Waffentrager"}})
	{
		const std::string& Key = Pair.first;
		char const* const& Caption = Pair.second;

		if (Theme == Key)
		{
			return Tr(Caption);
		}

	}

	if (Theme.starts_with("bp") && Theme.size() > 2 && std::isdigit(static_cast<unsigned char>(Theme[2])))
	{
		return Tr(Theme.size() < 6 ? "Barracks.BattlePass" : "Barracks.BattlePassSpecial") +
			   UiText::HString(Theme.substr(2));
	}

	for (const std::pair<std::string, char const*>& Pair : std::vector<std::pair<std::string, char const*>>{
			 {"hw", "Barracks.Halloween"}, {"bob", "Barracks.TeamClash"}, {"race", "Barracks.Racing"}})
	{
		const std::string& Prefix = Pair.first;
		char const* const& Caption = Pair.second;

		if (Theme.starts_with(Prefix) && Theme.size() == Prefix.size() + 2)
		{
			return Tr(Caption) + UiText::HString("20" + Theme.substr(Prefix.size()));
		}

	}

	if (Theme.starts_with("wt_"))
	{
		return Tr("Barracks.Waffentrager") + L" " + UiText::HString(Theme.substr(3));
	}

	if (Theme.starts_with("wt") && Theme.size() == 4)
	{
		return Tr("Barracks.Waffentrager") + UiText::HString(" 20" + Theme.substr(2));
	}

	return UiText::HString(Text.empty() ? Theme : Text);
}

void EditorWindow::OnBarracksTabChanged()
{
	int32_t Index = OwnedCrewList.SelectedIndex();
	CrewXp.Text(Index >= 0 && size_t(Index) < OwnedCrewRows.size()
					? UiText::HString(std::to_string(Roster.at(OwnedCrewRows[Index]).Info.FreeXp))
					: L"");
}

void EditorWindow::OnOwnedCrewFilterChanged()
{
	if (!BuildingBarracks)
	{
		Run(std::bind_front(&EditorWindow::RefreshOwnedCrew, this));
	}
}

void EditorWindow::OnRecruitFilterChanged()
{
	if (!BuildingBarracks)
	{
		Run(std::bind_front(&EditorWindow::RefreshRecruits, this));
	}
}

void EditorWindow::OnRecruitmentChoiceChanged(std::weak_ptr<RecruitmentForm> const& Weak,
											  void (EditorWindow::*Update)(RecruitmentForm&))
{
	if (std::shared_ptr<RecruitmentForm> Form = Weak.lock(); Form && !Form->Updating)
	{
		(this->*Update)(*Form);
	}
}

fire_and_forget EditorWindow::RecruitSelectedCrew()
{
	std::shared_ptr<EditorWindow> Lifetime = shared_from_this();

	try
	{
		int32_t Index = RecruitList.SelectedIndex();
		if (Index < 0 || size_t(Index) >= RecruitRows.size())
		{
			co_return;
		}

		if (!SaveData.GetAccount().GetRoot())
		{
			throw std::runtime_error(UiText::String(Tr("Save.NoSaveOpen")));
		}

		if (SaveData.GetAccount().IsLegacyJson())
		{
			throw std::runtime_error(UiText::String(Tr("Barracks.LegacyUnsupported")));
		}

		RecruitCandidate Candidate = Candidates.at(RecruitRows.at(Index));
		EnsureVehicleListings();
		std::vector<size_t> EligibleVehicles = VehicleListings.Select({});

		std::erase_if(EligibleVehicles, std::bind_front(ExcludeRecruitmentVehicle, std::cref(GameCatalog),
														std::cref(Candidate)));

		std::shared_ptr<RecruitmentForm> State = std::make_shared<RecruitmentForm>();
		State->Candidate = Candidate;
		State->EligibleVehicles = std::move(EligibleVehicles);
		State->Dialog = ContentDialog();
		std::weak_ptr<RecruitmentForm> Weak = State;
		Controls::StackPanel Content = UiLayout::Stack();
		Content.Children().Append(UiLayout::Label(
			UiText::HString(Candidate.Name) + L" · " + CrewTheme(Candidate.Theme, Candidate.ThemeLabel), 18));
		std::vector<hstring> NationNames = Nations();
		std::vector<hstring> Labels;

		for (int N = 0; N < 11; ++N)
		{
			if (Candidate.Allows(N))
			{
				State->Nations.push_back(N);
				Labels.push_back(NationNames[N]);
			}

		}

		if (Labels.empty())
		{
			throw std::runtime_error("No permitted recruitment nation");
		}

		State->Nation = UiLayout::Combo(Labels);
		State->Nation.Header(box_value(Tr("Barracks.Nation")));
		State->Nation.IsEnabled(Labels.size() > 1);
		State->Class = UiLayout::Combo({});
		State->Class.Header(box_value(Tr("Barracks.Class")));
		State->Vehicle = UiLayout::Combo({});
		State->Vehicle.Header(box_value(Tr("Barracks.Vehicle")));
		State->Role = UiLayout::Combo({});
		State->Role.Header(box_value(Tr("Barracks.Role")));

		for (Controls::ComboBox Control : {State->Nation, State->Class, State->Vehicle, State->Role})
		{
			Control.HorizontalAlignment(Xaml::HorizontalAlignment::Stretch);
			Content.Children().Append(Control);
		}

		Content.Children().Append(UiLayout::Label(Tr("Barracks.RecruitHelp"), 12));

		State->Nation.SelectionChanged(std::bind(&EditorWindow::OnRecruitmentChoiceChanged, this, Weak,
												 &EditorWindow::UpdateRecruitmentClasses));

		State->Class.SelectionChanged(std::bind(&EditorWindow::OnRecruitmentChoiceChanged, this, Weak,
												&EditorWindow::UpdateRecruitmentVehicles));

		State->Vehicle.SelectionChanged(std::bind(&EditorWindow::OnRecruitmentChoiceChanged, this, Weak,
												  &EditorWindow::UpdateRecruitmentRoles));

		UpdateRecruitmentClasses(*State);
		ContentDialog Dialog = State->Dialog;
		Dialog.XamlRoot(Root.XamlRoot());
		Dialog.Title(box_value(Tr("Barracks.Recruit")));
		Dialog.Content(UiLayout::Scroll(Content));
		Dialog.PrimaryButtonText(Tr("Barracks.Recruit"));
		Dialog.CloseButtonText(Tr("Save.Cancel"));

		Dialog.PrimaryButtonClick(std::bind(ValidateRecruitmentSelection, Weak, std::placeholders::_2));

		if (co_await Dialog.ShowAsync() != ContentDialogResult::Primary)
		{
			co_return;
		}

		int N = State->Nations.at(State->Nation.SelectedIndex());
		int C = State->Classes.at(State->Class.SelectedIndex());
		uint32_t V = GameCatalog.GetVehicles().at(State->Vehicles.at(State->Vehicle.SelectedIndex())).TypeCd;
		int R = State->Roles.at(State->Role.SelectedIndex());
		SaveData.Execute("Recruit selected crew",
						 std::bind(Barracks::Recruit, std::placeholders::_1, std::cref(GameCatalog),
								   std::cref(CrewNames), std::cref(Candidate), N, C, V, R));
		RefreshSave();
		SetStatus(Tr("Save.NewCrewAddedToTheBarracksNotSaved"));
	}
	catch (...)
	{
		Run(RethrowCurrentException);
	}
}

void EditorWindow::RefreshCrew()
{
	UiPerformance::Scope Timing = Performance.Measure("Save.RefreshBarracks");
	if (!BarracksTabs)
	{
		return;
	}

	BuildingBarracks = true;

	if (RosterRevision != SaveData.Revision())
	{
		int32_t Selected = OwnedTheme.SelectedIndex();
		std::string Theme =
			Selected > 0 && size_t(Selected) <= OwnedThemes.size() ? OwnedThemes[Selected - 1] : "";
		Roster = Barracks::Roster(SaveData.GetAccount(), GameCatalog, CrewNames);
		RecruitedKeys.clear();
		for (OwnedCrew const& Crew : Roster)
		{
			if (!Crew.RecruitKey.empty())
			{
				RecruitedKeys.insert(Crew.RecruitKey);
			}

		}

		RosterRevision = SaveData.Revision();
		std::map<std::string, std::string> Themes;
		for (OwnedCrew const& Crew : Roster)
		{
			Themes.try_emplace(Crew.Theme, Crew.ThemeLabel);
		}

		OwnedThemes.clear();
		OwnedTheme.Items().Clear();
		OwnedTheme.Items().Append(ThemeOption(Tr("Barracks.AllThemes")));
		int Selection = 0;

		for (const std::pair<std::string const, std::string>& Pair : Themes)
		{
			const std::string& Key = Pair.first;
			const std::string& Label = Pair.second;

			OwnedThemes.push_back(Key);
			OwnedTheme.Items().Append(ThemeOption(CrewTheme(Key, Label)));
			if (Key == Theme)
			{
				Selection = int(OwnedThemes.size());
			}

		}

		OwnedTheme.SelectedIndex(Selection);
	}

	if (Candidates.empty())
	{
		Candidates = Barracks::Candidates(CrewNames);
		std::map<std::string, std::string> Themes;
		for (RecruitCandidate const& Candidate : Candidates)
		{
			Themes.try_emplace(Candidate.Theme, Candidate.ThemeLabel);
		}

		RecruitThemes.clear();
		RecruitTheme.Items().Clear();
		RecruitTheme.Items().Append(ThemeOption(Tr("Barracks.AllThemes")));

		for (const std::pair<std::string const, std::string>& Pair : Themes)
		{
			const std::string& Key = Pair.first;
			const std::string& Label = Pair.second;

			RecruitThemes.push_back(Key);
			RecruitTheme.Items().Append(ThemeOption(CrewTheme(Key, Label)));
		}

		RecruitTheme.SelectedIndex(0);
	}

	BuildingBarracks = false;
	RefreshOwnedCrew();
	RefreshRecruits();
}

void EditorWindow::RefreshOwnedCrew()
{
	if (!OwnedCrewList)
	{
		return;
	}

	OwnedCrewRows.clear();
	std::vector<hstring> Labels;
	int32_t ThemeIndex = OwnedTheme.SelectedIndex();
	int Nation = OwnedNation.SelectedIndex() - 1;
	int32_t Class = OwnedClass.SelectedIndex();
	int Role = FilterRole(OwnedRole);
	std::vector<hstring> NationNames = Nations();

	for (size_t Index = 0; Index < Roster.size(); ++Index)
	{
		OwnedCrew const& Crew = Roster[Index];
		if (ThemeIndex > 0 && Crew.Theme != OwnedThemes.at(ThemeIndex - 1))
		{
			continue;
		}

		if (Nation >= 0 && (!Crew.Valid || Crew.Info.Nation != Nation))
		{
			continue;
		}

		if (Class > 0 && Crew.Class != Class)
		{
			continue;
		}

		if (Role && (!Crew.Valid || Crew.Info.Role != Role))
		{
			continue;
		}

		OwnedCrewRows.push_back(Index);
		winrt::hstring NationText = Crew.Valid ? NationNames[Crew.Info.Nation] : Tr("Barracks.Unknown");
		hstring Name =
			Crew.Name.empty() ? L"#" + UiText::HString(Crew.Key->Display()) : UiText::HString(Crew.Name);
		hstring Vehicle =
			Crew.VehicleName.empty()
				? Tr("Barracks.Unknown") + UiText::HString(" (" + std::to_string(Crew.TrainingCd) + ")")
				: UiText::HString(Crew.VehicleName);
		hstring State = Crew.VehicleId
							? Tr("Barracks.Mounted") + UiText::HString(Crew.MountedVehicle + " (#" +
																	   std::to_string(Crew.VehicleId) + ")")
							: Tr("Barracks.Standby");
		Labels.push_back(Name + L" · " + CrewTheme(Crew.Theme, Crew.ThemeLabel) + L"\n" + NationText +
						 L" · " + CrewClass(Crew.Class) + L" · " + Vehicle + L" · " +
						 CrewRole(Crew.Info.Role) + L"\n" + State);
	}

	UiLayout::SetListRows(OwnedCrewList, Labels);
}

void EditorWindow::RefreshRecruits()
{
	if (!RecruitList)
	{
		return;
	}

	RecruitRows.clear();
	std::vector<hstring> Labels;
	int32_t Theme = RecruitTheme.SelectedIndex();
	int Nation = RecruitNation.SelectedIndex() - 1;
	int Role = FilterRole(RecruitRole);
	std::vector<hstring> NationNames = Nations();

	for (size_t Index = 0; Index < Candidates.size(); ++Index)
	{
		RecruitCandidate const& Candidate = Candidates[Index];
		if (!Candidate.Repeatable && RecruitedKeys.contains(Candidate.Key))
		{
			continue;
		}

		if (Theme > 0 && Candidate.Theme != RecruitThemes.at(Theme - 1))
		{
			continue;
		}

		if (!Candidate.Allows(Nation, Role))
		{
			continue;
		}

		RecruitRows.push_back(Index);
		hstring NationsText, RolesText;
		int NationCount = 0, RoleCount = 0;

		for (int N = 0; N < 11; ++N)
		{
			if (Candidate.Allows(N))
			{
				if (NationCount++)
				{
					NationsText = NationsText + L", ";
				}

				NationsText = NationsText + NationNames[N];
			}

		}

		for (int R : {1, 4, 3, 5, 2})
		{
			if (Candidate.Allows(-1, R))
			{
				if (RoleCount++)
				{
					RolesText = RolesText + L", ";
				}

				RolesText = RolesText + CrewRole(R);
			}

		}

		if (NationCount == 11)
		{
			NationsText = Tr("Barracks.Unrestricted");
		}

		if (RoleCount == 5)
		{
			RolesText = Tr("Barracks.Unrestricted");
		}

		winrt::hstring Name =
			Candidate.Repeatable
				? Tr(Candidate.Variants.front().Female ? "Barracks.OrdinaryFemale" : "Barracks.OrdinaryMale")
				: UiText::HString(Candidate.Name);
		Labels.push_back(Name + L" · " + CrewTheme(Candidate.Theme, Candidate.ThemeLabel) + L"\n" +
						 Tr("Barracks.RoleRestriction") + L": " + RolesText + L" · " +
						 Tr("Barracks.NationRestriction") + L": " + NationsText);
	}

	UiLayout::SetListRows(RecruitList, Labels);
}

fire_and_forget EditorWindow::RemoveCrew(bool FromAccount)
{
	std::shared_ptr<EditorWindow> Lifetime = shared_from_this();

	try
	{
		int32_t Index = OwnedCrewList.SelectedIndex();
		if (Index < 0 || size_t(Index) >= OwnedCrewRows.size())
		{
			co_return;
		}

		OwnedCrew Crew = Roster.at(OwnedCrewRows.at(Index));
		if (!FromAccount && !Crew.VehicleId)
		{
			co_return;
		}

		hstring Detail = UiText::HString(Crew.Name + " (#" + Crew.Key->Display() + ")") + L"\n" +
						 CrewTheme(Crew.Theme, Crew.ThemeLabel) + L" · " + CrewRole(Crew.Info.Role) + L"\n" +
						 UiText::HString(Crew.VehicleName) + L"\n" +
						 Tr(FromAccount ? "Barracks.RemoveWarning" : "Barracks.DetachWarning");
		if (!(co_await Confirm(Tr(FromAccount ? "Barracks.RemoveFromAccount" : "Barracks.MoveToBarracks"),
							   Detail)))
		{
			co_return;
		}

		SaveData.Execute("Remove selected crew",
						 std::bind(Barracks::Dismiss, std::placeholders::_1, std::cref(Crew), FromAccount));
		RefreshSave();
	}
	catch (...)
	{
		Run(RethrowCurrentException);
	}
}

void EditorWindow::UpdateRecruitmentClasses(RecruitmentForm& Form)
{

	Form.Updating = true;
	Form.Classes.clear();
	Form.Class.Items().Clear();
	int32_t N = Form.Nation.SelectedIndex();
	std::set<int> Classes;

	if (N >= 0)
	{
		for (unsigned long long Index : Form.EligibleVehicles)
		{
			Vehicle const& Vehicle = GameCatalog.GetVehicles()[Index];
			if (Vehicle.NationId == Form.Nations.at(N))
			{
				if (int Class = Vehicle::ClassFromTags(Vehicle.Tags))
				{
					Classes.insert(Class);
				}

			}

		}

	}

	for (int Class : Classes)
	{
		Form.Classes.push_back(Class);
		Form.Class.Items().Append(box_value(CrewClass(Class)));
	}

	Form.Class.SelectedIndex(Form.Classes.empty() ? -1 : 0);
	Form.Class.IsEnabled(Form.Classes.size() > 1);
	Form.Updating = false;
	UpdateRecruitmentVehicles(Form);
}

void EditorWindow::UpdateRecruitmentRoles(RecruitmentForm& Form)
{

	Form.Roles.clear();
	Form.Role.Items().Clear();
	int32_t V = Form.Vehicle.SelectedIndex();

	if (V >= 0 && size_t(V) < Form.Vehicles.size())
	{
		Vehicle const& Vehicle = GameCatalog.GetVehicles()[Form.Vehicles[V]];

		for (int Role : Barracks::VehicleRoles(GameCatalog, Vehicle))
		{
			if (Form.Candidate.Allows(Vehicle.NationId, Role))
			{
				Form.Roles.push_back(Role);
				Form.Role.Items().Append(box_value(CrewRole(Role)));
			}

		}

	}

	Form.Role.SelectedIndex(Form.Roles.empty() ? -1 : 0);
	Form.Role.IsEnabled(Form.Roles.size() > 1);
	Form.Dialog.IsPrimaryButtonEnabled(!Form.Roles.empty());
}

void EditorWindow::UpdateRecruitmentVehicles(RecruitmentForm& Form)
{

	Form.Updating = true;
	Form.Vehicles.clear();
	Form.Vehicle.Items().Clear();
	int32_t C = Form.Class.SelectedIndex();
	int32_t N = Form.Nation.SelectedIndex();

	if (C >= 0 && N >= 0)
	{
		for (unsigned long long V : Form.EligibleVehicles)
		{
			Vehicle const& Vehicle = GameCatalog.GetVehicles()[V];

			if (Vehicle.NationId == Form.Nations.at(N) &&
				Vehicle::ClassFromTags(Vehicle.Tags) == Form.Classes.at(C))
			{
				Form.Vehicles.push_back(V);
				Form.Vehicle.Items().Append(
					box_value(UiText::HString(Vehicle.DisplayName + " · " + Vehicle.Model)));
			}

		}

	}

	Form.Vehicle.SelectedIndex(Form.Vehicles.empty() ? -1 : 0);
	Form.Vehicle.IsEnabled(Form.Vehicles.size() > 1);
	Form.Updating = false;
	UpdateRecruitmentRoles(Form);
}

void EditorWindow::ValidateRecruitmentSelection(std::weak_ptr<RecruitmentForm> const& Weak,
												Controls::ContentDialogButtonClickEventArgs const& Event)
{
	if (std::shared_ptr<RecruitmentForm> S = Weak.lock();
		!S || S->Nation.SelectedIndex() < 0 || S->Class.SelectedIndex() < 0 ||
		S->Vehicle.SelectedIndex() < 0 || S->Role.SelectedIndex() < 0)
	{
		Event.Cancel(true);
	}
}
