#pragma once
#include "ModelViewport.h"
#include "UiCommon.h"
#include "Barracks.h"
#include <atomic>
#include <array>

class EditorWindow : public std::enable_shared_from_this<EditorWindow>
{
		struct RecruitmentForm;

		Settings Preferences;
		UiPerformance Performance;
		Catalog GameCatalog;
		CrewCatalog CrewNames;
		SaveSession SaveData;
		VehicleWorkspace VehicleData;
		std::shared_ptr<DefaultResources const> NativeDefaults;
		std::unique_ptr<ParameterDefinitions> ParameterRules;
		std::atomic_bool CancelWork = false;
		bool Working{}, ClosePromptOpen{}, AllowClose{}, BuildingVehicle{}, CloseRequested{};
		std::string BaselineError;

		struct ParameterBinding
		{
				ParameterInfo Info;
				Controls::TextBox Input{nullptr};
		};

		std::vector<ParameterBinding> ParameterBindings;
		uint64_t ParameterGeneration{};
		Xaml::DispatcherTimer WriteStateTimer{nullptr};
		Xaml::DispatcherTimer EditTimer{nullptr};

		struct PendingTextEdit
		{
				winrt::weak_ref<Controls::TextBox> Input;
				std::function<bool(Controls::TextBox const&)> Commit;
				std::chrono::steady_clock::time_point Changed;
				bool Invalid{};
		};

		std::map<void*, PendingTextEdit> PendingTextEdits;
		bool CommittingText{}, RestoringSession{};
		std::vector<winrt::weak_ref<Controls::Control>> WriteControls;
		bool WasGameRunning{};
		std::array<Xaml::UIElement, 3> PageCache{nullptr, nullptr, nullptr};
		Controls::Grid PageHost{nullptr};
		int CurrentParameterCategory{}, CurrentSaveTab{};
		Controls::Pivot SaveTabs{nullptr};
		std::array<bool, 4> SaveTabDirty{true, true, true, true};
		int CurrentPage{}, CurrentVehicleTab{};
		size_t ActiveVehicle = SIZE_MAX;
		Xaml::Window Window{nullptr};
		Controls::NavigationView Navigation{nullptr};
		Controls::Grid Root{nullptr};
		Controls::TextBox GamePath{nullptr};
		Controls::TextBlock Status{nullptr};
		Controls::ProgressRing Busy{nullptr};
		Controls::ProgressBar WorkProgress{nullptr};
		Controls::Pivot VehicleTabs{nullptr};
		Controls::PivotItem ParameterItem{nullptr}, XmlItem{nullptr}, ArmorItem{nullptr};
		VehicleFilterControls VehicleFilters, GarageFilters, AddFilters;
		VehicleListIndex VehicleListings;
		Controls::ListView VehicleList{nullptr};
		Controls::TextBlock VehicleTitle{nullptr};
		std::vector<size_t> VehicleRows;
		std::vector<winrt::hstring> VehicleLabels;

		struct XmlPending
		{
				std::string Vehicle;
				VehicleValue Field;
				std::string Before;
				NamedAddress Names;
		};

		std::map<std::string, XmlPending> XmlDrafts;
		Controls::ComboBox DocumentList{nullptr};
		std::vector<std::string> VehicleDocuments;
		std::string ActiveDocument;
		Controls::TreeView XmlTree{nullptr};
		std::map<void*, NodeAddress> TreeAddresses;
		Controls::TextBlock XmlPath{nullptr}, XmlHint{nullptr};
		Controls::TextBox XmlValue{nullptr};
		Controls::TreeViewNode SelectedXmlNode{nullptr};
		NodeAddress SelectedXmlAddress;
		bool UpdatingXml{};
		std::shared_ptr<ModelViewport> ModelView;
		std::shared_ptr<Mesh> ActiveMesh;
		Controls::ListView ArmorMaterials{nullptr};
		Controls::TextBlock ArmorInfo{nullptr};
		Controls::TextBox ArmorThickness{nullptr};
		uint64_t ArmorGeneration{};
		std::string LoadedVehicle;
		std::map<uint32_t, VehicleValue> ArmorFields;
		bool UpdatingArmor{};
		Controls::TextBlock SavePath{nullptr};
		Controls::ListView GarageList{nullptr}, AddList{nullptr}, OwnedCrewList{nullptr},
			RecruitList{nullptr}, SaveFieldList{nullptr};
		Controls::TextBox SaveFieldSearch{nullptr}, CrewXp{nullptr};
		Controls::Pivot BarracksTabs{nullptr};
		Controls::ComboBox OwnedTheme{nullptr}, OwnedNation{nullptr}, OwnedClass{nullptr}, OwnedRole{nullptr},
			RecruitTheme{nullptr}, RecruitNation{nullptr}, RecruitRole{nullptr};
		std::vector<std::string> OwnedThemes, RecruitThemes;
		std::vector<OwnedCrew> Roster;
		std::vector<RecruitCandidate> Candidates;
		std::set<std::string> RecruitedKeys;
		std::vector<size_t> OwnedCrewRows, RecruitRows;
		std::vector<OwnedVehicle> GarageInventory;
		uint64_t InventoryRevision = UINT64_MAX, RosterRevision = UINT64_MAX;
		bool BuildingBarracks{};
		Controls::CheckBox AddWithCrew{nullptr};
		Controls::TextBox XpValue{nullptr}, SaveFieldValue{nullptr};
		std::map<std::string, Controls::TextBox> CurrencyInputs;
		std::vector<OwnedVehicle> GarageRows;
		std::vector<size_t> AddRows;
		std::vector<SaveProperty> SaveFields;

	protected:
		// Window and navigation
		void ApplyTheme();
		Controls::ScrollViewer BuildSettingsPage();
		void BuildShell();
		void OnAppWindowClosing(winrt::Microsoft::UI::Windowing::AppWindowClosingEventArgs const& Event);
		void OnEditorWindowClosed();
		void OnNavigationSelectionChanged(Controls::NavigationViewSelectionChangedEventArgs const& Event);
		void OnPaneDisplayModeChanged();
		winrt::fire_and_forget RequestClose();
		void ResetPageCache();
		void SaveSettingsFromControls(Controls::ComboBox const& Language,
			Controls::ComboBox const& Theme,
			Controls::TextBox const& Accent);
		void SelectNavigationPage(Controls::NavigationViewSelectionChangedEventArgs const& Event);
		void ShowPage(int Index);

		// Commands and feedback
		Controls::Button Button(char const* Key, std::function<void()> Action);
		IAsyncOperation<bool> Confirm(winrt::hstring Title, winrt::hstring Body);
		void InvokeButtonAction(std::function<void()> const& Action, bool ReadOnly);
		void Log(std::string const& Message) noexcept;
		winrt::fire_and_forget Message(winrt::hstring Title, winrt::hstring Body);
		static void RethrowCurrentException();
		void Run(std::function<void()> const& Action);
		void RunAction(void (EditorWindow::*Action)());
		void RunButtonAction(std::function<void()> const& Action, bool ReadOnly);
		std::vector<size_t> SelectedIndices(Controls::ListView const& List) const;
		void SetStatus(winrt::hstring const& Message);
		winrt::hstring Tr(char const* Key) const;

		// Deferred text edits and busy state
		void BindDeferredEdit(
			Controls::TextBox const& Input, std::function<bool(Controls::TextBox const&)> Commit);
		bool FlushTextEdits(bool Force = true, void* Only = nullptr);
		void OnDeferredTextChanged(
			std::function<bool(Controls::TextBox const&)> const& Commit, IInspectable const& Sender);
		void OnDeferredTextLostFocus(IInspectable const& Sender);
		void OnEditTimerTick();
		void OnWriteStateTimerTick();
		void RequireTextEdits();
		void SetWorking(bool Value, char const* StatusKey = nullptr);

		// Session loading
		IAsyncAction OpenSavePath(FileSystem::path Path);
		IAsyncAction RestoreSession();

		// Baseline and game resources
		Controls::Grid BuildBaselinePage();
		void ChooseGameFolder();
		winrt::fire_and_forget ImportBaseline(bool FromGame);
		void ReloadVehicleCatalog();
		void ReportCatalogScan(std::shared_ptr<EditorWindow> const& Lifetime,
			winrt::Microsoft::UI::Dispatching::DispatcherQueue const& Queue,
			winrt::hstring const& LoadingCaption,
			std::chrono::steady_clock::time_point& LastReport,
			std::string const& Detail);
		IAsyncAction ScanGame();
		void ShowCatalogScanDetail(winrt::hstring const& LoadingCaption, std::string const& Detail);

		// Vehicle list and tabs
		void ActivateSelectedVehicleTab();
		void ActivateVehicleTab(int Index);
		Controls::Grid BuildVehiclePage();
		void EnsureVehicleListings();
		void OnVehicleFilterChanged();
		void OnVehicleSelectionChanged();
		void OnVehicleTabChanged();
		void RefreshVehicles();
		void SelectVehicle();

		// Parameter editor
		void ApplyPriceChoice(Controls::ComboBox const& Currency, Vehicle const& Vehicle);
		Xaml::UIElement BuildParameterCategory(std::vector<ParameterInfo> const& Fields,
			Vehicle const& Vehicle,
			char const* Category,
			uint64_t Generation);
		std::vector<ParameterInfo> BuildParameterFields(Vehicle const& Vehicle);
		Controls::Grid BuildParameterPage();
		bool CommitParameterEdit(Controls::TextBlock const& Error,
			Vehicle const& Vehicle,
			ParameterInfo const& Info,
			uint64_t Generation,
			Controls::TextBox const& Input);
		void OnParameterCategoryChanged(std::shared_ptr<std::vector<ParameterInfo>> const& Fields,
			Vehicle const& Vehicle,
			uint64_t Generation,
			IInspectable const& Sender);
		void OnPriceChoiceChanged(Vehicle const& Vehicle, IInspectable const& Sender);
		void PopulateParameterCategory(std::shared_ptr<std::vector<ParameterInfo>> const& Fields,
			Vehicle const& Vehicle,
			uint64_t Generation,
			Controls::Pivot const& Tabs);

		// XML editor
		void ApplyXml();
		Controls::Grid BuildXmlPage();
		void ExpandSelectedXmlNode(Controls::TreeViewExpandingEventArgs const& Event);
		void ExpandXml(Controls::TreeViewNode const& Parent, NodeAddress const& Address);
		static bool IsXmlDraftForDocument(
			std::string const& Document, std::pair<std::string const, XmlPending> const& Pair);
		void OnXmlDocumentChanged();
		void OnXmlNodeExpanding(Controls::TreeViewExpandingEventArgs const& Event);
		void OnXmlNodeInvoked(
			Controls::TreeView const& Sender, Controls::TreeViewItemInvokedEventArgs const& Event);
		void OnXmlTextChanged();
		void RefreshXmlTree();
		winrt::fire_and_forget ResetXml();
		void SelectInvokedXmlNode(
			Controls::TreeView const& Sender, Controls::TreeViewItemInvokedEventArgs const& Event);
		void SelectXml(Controls::TreeViewNode const& Node);
		void ShowSelectedXmlDocument();
		Controls::TreeViewNode XmlNode(NodeAddress const& Address);

		// Model and armor
		bool ArmorVisible() const;
		Controls::Grid BuildModelPanel();
		bool CommitArmorThickness(
			std::shared_ptr<uint32_t> const& EditingMaterial, Controls::TextBox const& Input);
		void DeactivateArmor();
		winrt::fire_and_forget LoadModel();
		void OnArmorMaterialPicked(std::shared_ptr<uint32_t> const& EditingMaterial, uint32_t Material);
		void OnArmorMaterialSelected(
			std::shared_ptr<uint32_t> const& EditingMaterial, IInspectable const& Sender);
		void OnModelError(std::string const& Error);
		void RefreshModelArmor();
		void SelectArmorMaterial(std::shared_ptr<uint32_t> const& EditingMaterial, int Index);
		void UpdateArmorThickness(uint32_t Index);

		// Vehicle workspace operations
		winrt::fire_and_forget ApplyVehicleChanges();
		IAsyncAction ChangeGameFiles(bool Reset);
		void ExportChanges(bool Selected);
		void ImportChanges(bool Selected);
		static void ReportWorkspaceProgress(std::shared_ptr<EditorWindow> const& Lifetime,
			winrt::Microsoft::UI::Dispatching::DispatcherQueue const& Queue,
			std::string const& Stage,
			size_t Completed,
			size_t Total);
		winrt::fire_and_forget ResetAllVehicles();
		winrt::fire_and_forget ResetCurrentVehicle();
		void ShowWorkspaceProgress(std::string const& Stage, size_t Completed, size_t Total);

		// Save file and tabs
		void ActivateSaveTab(int Index);
		void ActivateSelectedSaveTab();
		void ApplyAccountCurrency();
		Controls::Grid BuildSavePage();
		winrt::fire_and_forget CloseSave();
		winrt::fire_and_forget LoadSave(bool Locate);
		void OnSaveTabChanged();
		void RefreshSave();
		void WriteSave(bool SaveAs);

		// Garage inventory
		winrt::fire_and_forget AddSelected();
		void AddVehiclesToAccount(std::vector<size_t> const& Vehicles,
			bool WithCrew,
			std::shared_ptr<EditorWindow> const& Lifetime,
			winrt::Microsoft::UI::Dispatching::DispatcherQueue const& Queue,
			SaveGame& Save);
		void ApplySelectedVehicleExperience();
		Controls::Grid BuildAddTab();
		Controls::Grid BuildInventoryTab();
		winrt::fire_and_forget Cleanup(CleanupKind Kind);
		winrt::fire_and_forget DeleteSelected();
		winrt::hstring DeletionPreview(std::vector<SaveIssue> const& Plan) const;
		void EnsureGarageInventory();
		void OnGarageSelectionChanged();
		void RefreshAdd();
		void RefreshGarage();
		std::set<int64_t> SelectedGarage() const;
		void SelectFilteredVehicles();
		void ShowSelectedVehicleExperience();
		void ShowVehicleAdditionProgress(std::string const& Progress);
		void WriteVehicleExperience(std::vector<size_t> const& Selection, int64_t Amount, SaveGame& Save);

		// Barracks
		void ApplyCrewExperience();
		Controls::Grid BuildCrewTab();
		winrt::hstring CrewClass(int Class) const;
		winrt::hstring CrewRole(int Role) const;
		winrt::hstring CrewTheme(std::string const& Theme, std::string const& Label) const;
		void OnBarracksTabChanged();
		void OnOwnedCrewFilterChanged();
		void OnRecruitFilterChanged();
		void OnRecruitmentChoiceChanged(
			std::weak_ptr<RecruitmentForm> const& Weak, void (EditorWindow::*Update)(RecruitmentForm&));
		winrt::fire_and_forget RecruitSelectedCrew();
		void RefreshCrew();
		void RefreshOwnedCrew();
		void RefreshRecruits();
		winrt::fire_and_forget RemoveCrew(bool FromAccount);
		void UpdateRecruitmentClasses(RecruitmentForm& Form);
		void UpdateRecruitmentRoles(RecruitmentForm& Form);
		void UpdateRecruitmentVehicles(RecruitmentForm& Form);
		static void ValidateRecruitmentSelection(std::weak_ptr<RecruitmentForm> const& Weak,
			Controls::ContentDialogButtonClickEventArgs const& Event);

		// Save fields
		void ApplySaveFieldValue();
		Controls::Grid BuildSaveFieldsTab();
		void OnSaveFieldSelectionChanged();
		void RefreshSaveFields();
		void ShowSelectedSaveField();

	public:
		explicit EditorWindow(Settings Input) : Preferences(std::move(Input)) {}

		void Initialize();
};
