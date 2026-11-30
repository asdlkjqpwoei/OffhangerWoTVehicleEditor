#include "VehicleWorkspace.h"
#include "VehicleParameters.h"
#include "VehicleFactory.h"
#include "SaveSession.h"
#include "Geometry.h"
#include "Crew.h"
#include "Barracks.h"
#include <iostream>
#include <sstream>
#include <fstream>
#include <windows.h>

namespace
{
	size_t Assertions{};
	FileSystem::path Output;

	void Add(Catalog& Catalogue, std::string const& Path, std::string const& Xml)
	{
		Resource Source;
		Source.Path = Path;
		Source.MemoryData = std::make_shared<Bytes const>(Xml.begin(), Xml.end());
		Catalogue.GetResources().Add(std::move(Source));
	}

	void Check(bool Value, char const* Message)
	{
		++Assertions;
		if (!Value)
		{
			throw std::runtime_error(Message);
		}
	}

	static void CompareDefinitionStructure(Section const& Full, SectionStructure const& Shape)
	{
		Check(Full.Name == Shape.Name && Full.ValueType == Shape.ValueType &&
				  Full.Children.size() == Shape.Children.size(),
			  "Structural parsing changed node identities or addresses");
		for (size_t Index = 0; Index < Full.Children.size(); ++Index)
		{
			CompareDefinitionStructure(Full.Children[Index], Shape.Children[Index]);
		}
	}

	Catalog Fixture()
	{
		Catalog Catalogue;

		for (char const* Model : {"A", "B"})
		{
			Vehicle Vehicle;
			Vehicle.Model = Model;
			Vehicle.Nation = "ussr";
			Vehicle.Name = "ussr:" + Vehicle.Model;
			Vehicle.NationId = 0;
			Vehicle.Id = Model[0];
			Vehicle.TypeCd = (Vehicle.Id << 8) | 1;
			Vehicle.Tier = 8;
			Vehicle.Listed = true;
			Vehicle.Enabled = true;
			Vehicle.DefinitionPath = "scripts/item_defs/vehicles/ussr/" + Vehicle.Model + ".xml";
			Vehicle.ListPath = "scripts/item_defs/vehicles/ussr/list.xml";
			Add(Catalogue, Vehicle.DefinitionPath,
				"<root><speedLimits><forward>40</forward><backward>15</backward></speedLimits>"
				"<offlinePatch><required>1</required></offlinePatch><hull><maxHealth>1200</maxHealth>"
				"<armor><armor_1>100</armor_1></armor></hull><engines><engineA>shared</engineA></engines>"
				"<chassis><track><terrainResistance>1 1.5 2</terrainResistance></track></chassis>"
				"<turrets0><turret><guns><gun><reloadTime>10</reloadTime></gun></guns></turret></turrets0></"
				"root>");
			Catalogue.GetVehicles().push_back(Vehicle);
		}

		Add(Catalogue, "scripts/item_defs/vehicles/ussr/list.xml",
			"<root><A><id>65</id><level>8</level><price>1000<gold/></price><tags>mediumTank "
			"premium</tags></A><B><id>66</id><level>8</level><price>2000</price><tags>mediumTank</tags></B></"
			"root>");
		Add(Catalogue, "scripts/item_defs/vehicles/ussr/components/engines.xml",
			"<root><shared><engineA><power>600</power><fireProbability>0.2</fireProbability></"
			"engineA><unrelated><power>900</power></unrelated></shared></root>");

		return Catalogue;
	}

	Bytes GameCacheFixture(std::string const& Marker = "vehicle data")
	{
		ValuePtr Root = Value::Make(ValueKind::Dictionary);
		ValuePtr Version = Value::Make(ValueKind::Tuple);
		Version->Items.push_back(Value::FromBytes("fixture-client"));
		Root->Set("version", Version);
		ValuePtr Entries = Value::MakeList();

		for (char const* Name : {"vehicles_list", "vehicles_cache", "gui_items_params_cache", "unrelated"})
		{
			ValuePtr Entry = Value::Make(ValueKind::Tuple), Payload = Value::Make(ValueKind::Tuple);
			ValuePtr Serializer = Value::Make(ValueKind::Global);
			Serializer->Text = "persistent_data_cache_common.serializers\nWGPickleSerializer";
			Payload->Items = {
				Value::FromBytes(std::string(Name) == "unrelated" ? "keep this payload" : Marker),
				Serializer};
			Entry->Items = {Value::FromBytes(Name), Payload};
			Entries->Items.push_back(Entry);
		}

		Root->Set("data", Entries);

		return Pickle::Write(Root);
	}

	YAML::Node ReadManifest(FileSystem::path const& Path, std::string const& Name)
	{
		Archive Package(Path);

		for (ZipEntry const& Entry : Package.GetEntries())
		{
			if (Entry.Name == Name)
			{
				Bytes Data = Package.Read(Entry);
				return YAML::Load(std::string(Data.begin(), Data.end()));
			}

		}

		throw std::runtime_error("Missing test manifest");
	}

	template <class Action> void Reject(Action const& Function, char const* Message)
	{
		bool Failed{};

		try
		{
			Function();
		}
		catch (std::exception const&)
		{
			Failed = true;
		}

		Check(Failed, Message);
	}

	void RewriteManifest(FileSystem::path const& Path, std::string const& Name, YAML::Node const& Manifest)
	{
		Archive Package(Path);
		std::vector<std::pair<std::string, Bytes>> Entries;
		for (ZipEntry const& Entry : Package.GetEntries())
		{
			if (Entry.Name != Name)
			{
				Entries.emplace_back(Entry.Name, Package.Read(Entry));
			}

		}

		std::string Text = YamlFile::Emit(Manifest);
		Entries.emplace_back(Name, Bytes(Text.begin(), Text.end()));
		Archive::WriteZip(Path, Entries);
	}

	void TestDefinitionStructure()
	{
		std::string Xml = "<root flag='kept'><values><integer>-129</integer>"
						  "<vector>1.25 -2 0.03125</vector><boolean>true</boolean>"
						  "<binary>AP+A</binary><real>+1.25 2e0</real><decimal>2.0</decimal>"
						  "<whole>2</whole><wholeVector>1 2 3</wholeVector>"
						  "<invalid>1.25bad</invalid><nonfinite>nan 2.0</nonfinite>"
						  "</values><same>one</same><same>two</same><empty/></root>";
		DataSection Document = DataSection::Parse(Bytes(Xml.begin(), Xml.end()));
		Section& Values = *Document.GetRoot().Child("values");

		for (const std::pair<std::string, int>& Pair : std::vector<std::pair<std::string, int>>{
				 {"integer", 2}, {"vector", 3}, {"wholeVector", 3}, {"boolean", 4}, {"binary", 5}})
		{
			const std::string& Name = Pair.first;
			const int& Type = Pair.second;

			Section& Node = *Values.Child(Name);
			Node.ValueType = Type;
			Node.Edited = true;
		}

		for (bool Packed : {false, true})
		{
			Document.SetPacked(Packed);
			Bytes Data = Document.Serialize();
			CompareDefinitionStructure(DataSection::Parse(Data).GetRoot(), DataSection::ParseStructure(Data));
			SectionStructure Shape = DataSection::ParseStructure(Data);
			const std::vector<SectionStructure>& Numbers = Shape.Children.front().Children;

			for (SectionStructure const& Number : Numbers)
			{
				Check(Number.RealNumber ==
						  (Number.Name == "vector" || Number.Name == "real" || Number.Name == "decimal" ||
						   (Packed && Number.Name == "wholeVector")),
					  "Structural numeric evidence misclassified a scalar/vector");
			}

			Data.resize(Data.size() / 2);
			Reject(std::bind_front(&DataSection::ParseStructure, std::ref(Data)),
				   "Truncated structural XML was accepted");
		}

		for (const std::pair<unsigned int, unsigned int>& Pair :
			 std::vector<std::pair<uint32_t, uint32_t>>{{2, 3}, {3, 2}, {7, 0}})
		{
			unsigned const int& Type = Pair.first;
			unsigned const int& Length = Pair.second;

			Bytes Invalid;
			BinaryData::Put32(Invalid, 0x62a14e45);
			Invalid.insert(Invalid.end(), {0, 0});
			BinaryData::Put16(Invalid, 0);
			BinaryData::Put32(Invalid, (Type << 28) | Length);
			Invalid.resize(Invalid.size() + Length);
			Reject(std::bind_front(&DataSection::Parse, std::ref(Invalid)),
				   "Invalid packed scalar was accepted");
			Reject(std::bind_front(&DataSection::ParseStructure, std::ref(Invalid)),
				   "Structural parsing bypassed packed scalar validation");
		}
	}

	void WriteInvalidBalance(SaveGame& Account)
	{
		Account.SetCurrency("credits", 300);
		Account.SetCurrency("gold", -1);
	}

	void TestFormats()
	{
		YAML::Node Ui = YamlFile::Read(FileSystem::path(OHEDITOR_SOURCE_DIRECTORY) / "assets/Config/ui.yaml");
		for (YAML::detail::iterator_value Entry : Ui["strings"])
		{
			Check(Entry.second["zh"].IsScalar() && Entry.second["en"].IsScalar(),
				  "A bilingual UI entry is invalid");
		}

		ValuePtr Root = Value::Make(ValueKind::Dictionary);
		ValuePtr Shared = Value::MakeList();
		Shared->Items = {Value::Number(INT64_MIN), Value::Number(INT64_MAX)};
		Root->Set("a", Shared);
		Root->Set("b", Shared);
		Root->Set("binary", Value::FromBytes(Bytes{0, 255, 128}));
		ValuePtr Restored = Pickle::Read(Pickle::Write(Root));
		Check(Pickle::Equal(Root, Restored) && Restored->Get("a") == Restored->Get("b"),
			  "Pickle values or aliases changed");
		std::string Text = "<root><n>100</n><vectors>1 2 3</vectors></root>";
		DataSection Definition = DataSection::Parse(Bytes(Text.begin(), Text.end()));
		Definition.SetPacked(true);
		Check(DataSection::Parse(Definition.Serialize()).Xml() == Definition.Xml(),
			  "Packed XML roundtrip failed");
		FileSystem::path Path = Output / "hash.txt";
		FileIO::WriteText(Path, "abc");
		Check(FileIO::Sha256File(Path) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
			  "SHA256 mismatch");
		Reject(std::bind_front(&FileIO::NormalizeResourcePath, "../escape.xml"),
			   "Resource traversal accepted");
		SaveSession Save;
		Save.GetAccount().SetRoot(Value::Make(ValueKind::Dictionary));
		Save.GetAccount().GetRoot()->Set("credits", Value::Number(100));

		Reject(std::bind_front(&SaveSession::Execute, std::ref(Save), "invalid", WriteInvalidBalance),
			   "Invalid save batch accepted");

		Check(Save.GetAccount().Currency("credits") == 100, "Failed save batch did not roll back");
	}

	void TestResourceIndexPaths()
	{
		FileSystem::path Root = Output / "resource-index";
		std::string ResourcePath = std::string("scripts/item_defs/vehicles/ussr/A.xml");
		FileSystem::path Override = Root / "res_mods/current" / TextUtils::Wide(ResourcePath);
		std::string Current = "<root><hull><maxHealth>100</maxHealth></hull></root>";
		FileIO::WriteText(Root / "paths.xml",
						  "<root><Paths><Path>./res_mods/current/../current</Path></Paths></root>");
		FileIO::WriteText(Root / "res" / TextUtils::Wide(ResourcePath), "<root>original</root>");
		FileIO::WriteText(Override, Current);
		FileIO::WriteText(Root / "res_mods/current/Extra/extension.xml",
						  "<root><IsEnabled>true</IsEnabled></root>");
		FileIO::WriteText(Root / "res_mods/current/Extra" / TextUtils::Wide(ResourcePath), Current);
		ResourceIndex Index;
		Index.Scan(Root);
		Check(Index.Find(ResourcePath) &&
				  Index.Find(ResourcePath)->Read() == Bytes(Current.begin(), Current.end()),
			  "Lexical resource paths changed override precedence");
		Check(Index.Find("Extra/extension.xml") && Index.Find("Extra/" + ResourcePath),
			  "An extension's virtual resource paths were changed");
		Check(Index.GetLoadedSignature() == ResourceIndex::GameSignature(FileSystem::relative(Root)),
			  "Relative and absolute game roots produced different resource signatures");
		std::string Previous = Index.GetLoadedSignature();
		Current += "<!-- changed -->";
		FileIO::WriteText(Override, Current);
		Check(ResourceIndex::GameSignature(Root) != Previous,
			  "Resource signature stopped detecting changed files");
		Index.Scan(Root);
		Check(Index.Find(ResourcePath)->Read() == Bytes(Current.begin(), Current.end()),
			  "Reloading a resource index retained stale override content");
	}

	static void AddFixtureCrewMember(SaveSession& Session, int64_t Id, int Role, int64_t VehicleId)
	{
		ValuePtr Record = Value::Make(ValueKind::Dictionary);
		Record->Set("compDescr", Value::FromBytes(CrewDescriptor::Build(0, 65, Role, {1, 2, 3})));
		Record->Set("vehicle", Value::Number(VehicleId));
		Session.GetAccount().GetRoot()->Get("tankmen")->Set(Id, Record);
	}

	static RecruitCandidate const& FindRecruitCandidate(std::vector<RecruitCandidate> const& Candidates,
														char const* Key)
	{
		return *std::ranges::find(Candidates, std::string_view(Key), &RecruitCandidate::Key);
	}

	bool IsBrokenInventoryEntry(SaveIssue const& Issue)
	{
		return Issue.InventoryKey->Text == "broken-a";
	}

	bool IsFixtureCommander(OwnedCrew const& Crew)
	{
		return Crew.Id == 10;
	}

	static std::string MakeCrewGroupXml(std::string Key, std::string Roles, int Id)
	{
		return "<" + Key + "><roles>" + Roles + "</roles><firstNames><_" + std::to_string(Id) + ">First</_" +
			   std::to_string(Id) + "></firstNames><lastNames><_" + std::to_string(Id + 1) + ">Last</_" +
			   std::to_string(Id + 1) + "></lastNames><icons><_" + std::to_string(Id + 2) + ">portrait</_" +
			   std::to_string(Id + 2) + "></icons></" + Key + ">";
	}

	static ValuePtr MakeLegacyGarageRecord(uint16_t Type)
	{
		ValuePtr P = Value::Make(ValueKind::Dictionary);
		P->Set("compDescr", Value::FromBytes(Bytes{1, uint8_t(Type), uint8_t(Type >> 8)}));
		P->Set("shells", Value::MakeList());
		return P;
	}

	void RecruitFirstCrewMember(int64_t& First, Catalog const& Catalogue, CrewCatalog const& Names,
								RecruitCandidate const& Limited, SaveGame& Save)
	{
		First =
			Barracks::Recruit(Save, Catalogue, Names, Limited, 0, 2, Catalogue.GetVehicles()[0].TypeCd, 1);
	}

	void RecruitOutsideVehicleBound(SaveGame& BoundSave, Catalog const& Catalogue, CrewCatalog const& Names,
									RecruitCandidate const& Bound)
	{
		Barracks::Recruit(BoundSave, Catalogue, Names, Bound, 0, 2, Catalogue.GetVehicles()[0].TypeCd, 3);
	}

	void TestBarracksAndCleanup()
	{
		Catalog Catalogue = Fixture();

		for (Vehicle& Vehicle : Catalogue.GetVehicles())
		{
			Vehicle.Tags = "mediumTank";
			Vehicle.DisplayName = Vehicle.Model;
		}

		Add(Catalogue, Catalogue.GetVehicles()[0].DefinitionPath,
			"<root><crew><commander/><gunner/><driver/><loader/><radioman/></crew></root>");
		Add(Catalogue, Catalogue.GetVehicles()[1].DefinitionPath, "<root><crew><driver/></crew></root>");
		Add(Catalogue, "scripts/item_defs/tankmen/tankmen.xml",
			"<root><roles><commander/><radioman/><driver/><gunner/><loader/></roles><skills><repair/"
			"><camouflage/"
			"><brotherhood/></skills></root>");
		std::vector<std::string> Nations = {"ussr",	 "germany", "usa",	  "china",	"france", "uk",
											"japan", "czech",	"sweden", "poland", "italy"};

		for (int N = 0; N < 11; ++N)
		{
			Add(Catalogue, "scripts/item_defs/tankmen/" + Nations[N] + ".xml",
				"<root><normalGroups>" + MakeCrewGroupXml("men1", "", 1) +
					MakeCrewGroupXml("men_open", "", 100) +
					(N == 0
						 ? MakeCrewGroupXml("men_limited_commander", "commander", 200) +
							   MakeCrewGroupXml("bp-commander-1_1", "commander", 400) +
							   MakeCrewGroupXml("bp-commander-1_2", "commander", 500) +
							   "<commander_solo><roles>commander</roles><firstNames><_300>Solo</_300></"
							   "firstNames>"
							   "<lastNames><_301>?empty?</_301></lastNames><icons><_302>solo</_302></icons></"
							   "commander_solo>"
						 : "") +
					"</normalGroups></root>");
		}

		CrewCatalog Names;
		Names.Scan(Catalogue);
		Check(Names.GetBrotherhoodSkill() == 8 && CrewDescriptor::RoleId("gunner") == 4 &&
				  CrewDescriptor::RoleId("radioman") == 2,
			  "Native role or Brothers in Arms ids are incorrect");
		std::vector<RecruitCandidate> Candidates = Barracks::Candidates(Names);
		RecruitCandidate const& Open = FindRecruitCandidate(Candidates, "men_open:0");
		RecruitCandidate const& Limited = FindRecruitCandidate(Candidates, "men_limited_commander:0");
		RecruitCandidate const& Solo = FindRecruitCandidate(Candidates, "commander_solo:0");
		Check(!Solo.Theme.empty() && Solo.ThemeLabel == "Solo" && Solo.Name == "Solo",
			  "A role-prefixed identity lost its theme or exposed an empty name placeholder");
		Check(FindRecruitCandidate(Candidates, "bp-commander-1_1:0").Theme ==
				  FindRecruitCandidate(Candidates, "bp-commander-1_2:0").Theme,
			  "Native aliases for the same Battle Pass event were split into separate themes");
		Check(Open.Variants.size() == 11 && Open.Allows(9, 5) && Open.Allows(2, 4),
			  "Unrestricted cross-nation crew were not merged or filterable");
		Check(Limited.Allows(0, 1) && !Limited.Allows(2, 1) && !Limited.Allows(0, 4),
			  "Native recruitment restrictions were lost");
		SaveSession Session;
		Session.GetAccount().SetRoot(Value::Make(ValueKind::Dictionary));
		Session.GetAccount().GetRoot()->Set("vehicles", Value::Make(ValueKind::Dictionary));
		int64_t First{};

		Session.Execute("Recruit",
						std::bind_front(RecruitFirstCrewMember, std::ref(First), std::cref(Catalogue),
										std::cref(Names), std::cref(Limited)));

		std::vector<OwnedCrew> Roster = Barracks::Roster(Session.GetAccount(), Catalogue, Names);
		Check(Roster.size() == 1 && !Roster[0].VehicleId &&
				  Roster[0].Info.Skills == std::vector<uint8_t>{8} && Roster[0].Info.LastSkillLevel == 100 &&
				  Roster[0].Info.FreeSkills == 1 && Roster[0].Info.EfficiencyXp == 100000,
			  "Recruited crew lack full proficiency or gifted fully trained Brothers in Arms");
		Check(Roster[0].Theme == "limited" && Names.NameFor(Roster[0].Info) == "First Last",
			  "Owned crew identity or theme is missing");
		Check(Roster[0].RecruitKey == Limited.Key, "Owned crew is not linked to its recruitment entry");

		Reject(std::bind_front(&SaveSession::Execute, std::ref(Session), "Duplicate special crew",
							   std::bind(Barracks::Recruit, std::placeholders::_1, std::cref(Catalogue),
										 std::cref(Names), std::cref(Limited), 0, 2,
										 Catalogue.GetVehicles()[0].TypeCd, 1)),
			   "An owned special crew member was recruited twice");

		::Bytes Before = Pickle::Write(Session.GetAccount().GetRoot());

		for (std::tuple<int, int, unsigned int, int> Request :
			 {std::tuple(2, 2, Catalogue.GetVehicles()[0].TypeCd, 1),
			  std::tuple(0, 1, Catalogue.GetVehicles()[0].TypeCd, 1),
			  std::tuple(0, 2, Catalogue.GetVehicles()[0].TypeCd, 4),
			  std::tuple(0, 2, Catalogue.GetVehicles()[1].TypeCd, 1)})
		{
			Reject(
				std::bind_front(&SaveSession::Execute, std::ref(Session), "Invalid recruitment",
								std::bind(Barracks::Recruit, std::placeholders::_1, std::cref(Catalogue),
										  std::cref(Names), std::cref(Limited), std::get<0>(Request),
										  std::get<1>(Request), std::get<2>(Request), std::get<3>(Request))),
				"Invalid recruitment accepted");

			Check(Pickle::Write(Session.GetAccount().GetRoot()) == Before,
				  "Rejected recruitment changed account data");
		}

		ValuePtr Tankmen = Session.GetAccount().GetRoot()->Get("tankmen");
		std::string DescriptorBefore = Tankmen->Get(First)->Get("compDescr")->Text;
		Session.Execute("XP", std::bind(Barracks::SetExperience, std::placeholders::_1, std::cref(Roster[0]),
										1234567890u));
		std::string DescriptorAfter =
			Session.GetAccount().GetRoot()->Get("tankmen")->Get(First)->Get("compDescr")->Text;
		CrewInfo Info = CrewDescriptor::Parse(Bytes(DescriptorAfter.begin(), DescriptorAfter.end()));
		Check(Info.FreeXp == 1234567890 && Info.Skills == std::vector<uint8_t>{8} && Info.FreeSkills == 1,
			  "Crew XP edit changed skills or XP byte order");
		for (size_t I = 0; I < DescriptorBefore.size(); ++I)
		{
			if (I < Info.PassportOffset + 6 || I >= Info.PassportOffset + 10)
			{
				Check(DescriptorBefore[I] == DescriptorAfter[I], "Crew XP edit changed unrelated bytes");
			}

		}

		Reject(std::bind_front(Barracks::SetExperience, std::ref(Session.GetAccount()), std::cref(Roster[0]),
							   4000000001u),
			   "Out-of-range crew XP accepted");

		for (int I = 0; I < 5; ++I)
		{
			AddFixtureCrewMember(Session, 10 + I, I + 1, 20);
		}

		ValuePtr VehicleRecord = Value::Make(ValueKind::Dictionary);
		ValuePtr Seats = Value::MakeList();
		for (int I = 0; I < 5; ++I)
		{
			Seats->Items.push_back(Value::Number(10 + I));
		}

		Seats->Items.push_back(Value::Number(10));
		VehicleRecord->Set("crew", Seats);
		VehicleRecord->Set("compDescr", Value::FromBytes(Bytes{1, 65, 0}));
		Session.GetAccount().GetRoot()->Get("vehicles")->Set(20, VehicleRecord);
		Roster = Barracks::Roster(Session.GetAccount(), Catalogue, Names);
		Check(Roster.size() == 6 && !Roster[0].VehicleId,
			  "Barracks crew were not placed before mounted crew");
		std::vector<int> SortedRoles;
		for (OwnedCrew const& Crew : Roster)
		{
			if (Crew.VehicleId)
			{
				SortedRoles.push_back(Crew.Info.Role);
			}

		}

		Check(SortedRoles == std::vector<int>({1, 4, 3, 5, 2}),
			  "Mounted crew are not grouped in the required primary role order");
		OwnedCrew Commander = *std::find_if(Roster.begin(), Roster.end(), IsFixtureCommander);
		Session.Execute("Detach",
						std::bind(Barracks::Dismiss, std::placeholders::_1, std::cref(Commander), false));
		Check(Seats->Items[0]->Kind == ValueKind::None && Seats->Items[5]->Kind == ValueKind::None &&
				  Session.GetAccount().GetRoot()->Get("tankmen")->Get(10)->Get("vehicle")->AsInt() == 0,
			  "Detaching a crew member left vehicle references");
		Check(Seats->Items[1]->AsInt() == 11 && Session.GetAccount().GetRoot()->Get("tankmen")->Get(11),
			  "Detaching affected another crew member");
		Session.Execute("Dismiss",
						std::bind(Barracks::Dismiss, std::placeholders::_1, std::cref(Commander), true));
		Check(!Session.GetAccount().GetRoot()->Get("tankmen")->Get(10) &&
				  Session.GetAccount().GetRoot()->Get("tankmen")->Get(11),
			  "Dismissing one crew removed another crew record");
		ParameterDefinitions Rules(FileSystem::path(OHEDITOR_SOURCE_DIRECTORY) /
								   "assets/Config/parameters.yaml");

		for (char const* Tags :
			 {"observer private lightTank", "lightTank event_battles battle_royale", "mediumTank testTank"})
		{
			Vehicle System = Catalogue.GetVehicles().front();
			System.Tags = Tags;
			VehicleCategory Category = Rules.Classify(System, nullptr, &Catalogue);
			Check(Category.HiddenByDefault && Category.Kind == "unavailable",
				  "A system or mode vehicle leaked into normally obtainable vehicles");
		}

		Vehicle External = Catalogue.GetVehicles().front();
		External.Extension = true;

		for (char const* Tags : {"mediumTank special secret testTank", "mediumTank testVehicle"})
		{
			External.Tags = Tags;
			Check(!Rules.Classify(External, nullptr, &Catalogue).HiddenByDefault,
				  "A registered extension vehicle was hidden by an inherited client test flag");
		}

		for (char const* Tags : {"mediumTank observer", "mediumTank event_battles",
								 "mediumTank battle_royale", "mediumTank rental", "mediumTank bob"})
		{
			External.Tags = Tags;
			Check(Rules.Classify(External, nullptr, &Catalogue).HiddenByDefault,
				  "An extension's mode, NPC or rental vehicle escaped the unavailable filter");
		}

		External.Tags = "mediumTank testTank";
		External.Enabled = false;
		Check(Rules.Classify(External, nullptr, &Catalogue).HiddenByDefault,
			  "An extension test flag bypassed the disabled-registration check");
		External.Enabled = true;
		External.Listed = false;
		Check(Rules.Classify(External, nullptr, &Catalogue).HiddenByDefault,
			  "An extension test flag bypassed the missing-registration check");
		Vehicle Decoration = Catalogue.GetVehicles().front();
		Decoration.Tags = "mediumTank testTankDecoration bobblehead event_battles_style";
		Check(!Rules.Classify(Decoration, nullptr, &Catalogue).HiddenByDefault,
			  "A partial tag match hid an unrelated vehicle");
		Vehicle Rental = Catalogue.GetVehicles()[0];
		Rental.Id = 67;
		Rental.TypeCd = 67 * 256 + 1;
		Rental.Model = "A_r";
		Rental.Name = "ussr:A_r";
		Catalogue.GetVehicles().push_back(Rental);
		ValuePtr Garage = Session.GetAccount().GetRoot()->Get("vehicles");

		Garage->Set(21, MakeLegacyGarageRecord(65));
		Garage->Set(22, MakeLegacyGarageRecord(67));
		Garage->Set(23, MakeLegacyGarageRecord(999));
		Garage->Pairs.emplace_back(Value::FromBytes("broken-a"), Value::Make(ValueKind::None));
		Garage->Pairs.emplace_back(Value::FromBytes("broken-b"), MakeLegacyGarageRecord(999));
		std::vector<SaveIssue> Invalid = Session.PreviewCleanup(Catalogue, CleanupKind::Invalid, Rules);
		std::vector<SaveIssue> Unavailable =
			Session.PreviewCleanup(Catalogue, CleanupKind::Unavailable, Rules);
		Check(Invalid.size() == 3 && Unavailable.size() == 1 && Unavailable[0].InventoryId == 22,
			  "Invalid, unavailable and duplicate vehicles were not distinguished");
		Check(!Unavailable[0].DataFields.empty() && Unavailable[0].DataFields[0].find("compDescr =") == 0,
			  "Deletion preview omits affected vehicle data");
		SaveIssue Exact = *std::find_if(Invalid.begin(), Invalid.end(), IsBrokenInventoryEntry);
		Session.Execute(
			"Remove malformed key",
			std::bind(&SaveGame::RemoveVehicleEntry, std::placeholders::_1, std::cref(Exact.InventoryKey)));
		Check(!Garage->Get("broken-a") && Garage->Get("broken-b"),
			  "Malformed-key deletion targeted the wrong inventory record");
		SaveGame Legacy;
		Legacy.SetLegacyJson(true);
		Legacy.SetRoot(Value::Make(ValueKind::Dictionary));
		ValuePtr LegacyVehicles = Value::Make(ValueKind::Dictionary);
		Legacy.GetRoot()->Set("vehicles", LegacyVehicles);
		ValuePtr LegacyRecord = Value::Make(ValueKind::Dictionary);
		ValuePtr LegacySeats = Value::Make(ValueKind::Dictionary);
		ValuePtr Encoded = Value::Make(ValueKind::Unicode);
		Encoded->Text = BinaryData::Base64(CrewDescriptor::Build(0, 65, 1, {1, 2, 3}, false, false, true));
		LegacySeats->Set("0", Encoded);
		LegacyRecord->Set("crew", LegacySeats);
		LegacyVehicles->Set("16641", LegacyRecord);
		std::vector<OwnedCrew> LegacyRoster = Barracks::Roster(Legacy, Catalogue, Names);
		Check(LegacyRoster.size() == 1, "Legacy embedded crew were omitted");
		Barracks::SetExperience(Legacy, LegacyRoster[0], 7654321);
		Check(CrewDescriptor::Parse(BinaryData::Unbase64(LegacySeats->Get("0")->Text), true).FreeXp ==
				  7654321,
			  "Legacy XP byte order is incorrect");
		Reject(std::bind_front(&Barracks::Dismiss, std::ref(Legacy), std::ref(LegacyRoster[0]), false),
			   "Legacy barracks storage was invented");
		Barracks::Dismiss(Legacy, LegacyRoster[0], true);
		Check(LegacySeats->Pairs.empty(), "Legacy selected crew removal failed");
		SaveGame BoundSave;
		BoundSave.SetRoot(Value::Make(ValueKind::Dictionary));
		BoundSave.GetRoot()->Set("vehicles", Value::Make(ValueKind::Dictionary));
		RecruitCandidate Bound = Open;
		for (RecruitVariant& Variant : Bound.Variants)
		{
			Variant.Vehicles = {"ussr:B"};
		}

		Reject(std::bind_front(RecruitOutsideVehicleBound, std::ref(BoundSave), std::cref(Catalogue),
							   std::cref(Names), std::cref(Bound)),
			   "A vehicle-bound recruit was assigned to another vehicle");
		Barracks::Recruit(BoundSave, Catalogue, Names, Bound, 0, 2, Catalogue.GetVehicles()[1].TypeCd, 3);
		std::vector<OwnedCrew> BoundRoster = Barracks::Roster(BoundSave, Catalogue, Names);
		Check(BoundRoster.size() == 1 && BoundRoster[0].Info.Vehicle == 66 && BoundRoster[0].Info.Role == 3,
			  "Permitted vehicle-bound recruitment failed");
		Barracks::Dismiss(BoundSave, BoundRoster[0], true);
		Vehicle Extended = Catalogue.GetVehicles()[0];
		Extended.Id = 700;
		Extended.TypeCd = 700 * 256 + 1;
		Extended.Name = "ussr:Extended";
		Catalogue.GetVehicles().push_back(Extended);
		Barracks::Recruit(BoundSave, Catalogue, Names, Open, 0, 2, Extended.TypeCd, 4);
		CrewInfo ExtendedCrew = Barracks::Roster(BoundSave, Catalogue, Names).at(0).Info;
		Check(ExtendedCrew.Vehicle == 700 && ExtendedCrew.Role == 4 &&
				  ExtendedCrew.Skills == std::vector<uint8_t>{8} && ExtendedCrew.FreeSkills == 1,
			  "Extended vehicle ids displaced gifted skill or passport fields");
	}

	bool ExcludeModelNodes(bool& VisitedExcludedChild, Section const& Node, std::string const& Path,
						   DocumentScope const&)
	{
		VisitedExcludedChild |= Path.starts_with("/models/");
		return Node.Name != "models";
	}

	bool IsModelField(VehicleValue const& Field)
	{
		return Field.DisplayPath.starts_with("/models/");
	}

	void TestFilteredValues()
	{
		Catalog Catalogue = Fixture();
		Vehicle const& Vehicle = Catalogue.GetVehicles().front();
		Add(Catalogue, Vehicle.DefinitionPath,
			"<root><hull><maxHealth>1200</maxHealth></hull><chassis><track/></chassis>"
			"<models><nested><reloadTime>999</reloadTime></nested></models>"
			"<engines><engineA>shared</engineA></engines>"
			"<same>1</same><same>2</same><group><same>3</same><same>4</same></group></root>");
		VehicleWorkspace Workspace;
		Workspace.Open(Catalogue, nullptr, {}, Output / "filtered-values");
		std::vector<VehicleValue> All = Workspace.Values(Vehicle);
		bool VisitedExcludedChild = false;

		std::vector<VehicleValue> Filtered =
			Workspace.Values(Vehicle, std::bind_front(ExcludeModelNodes, std::ref(VisitedExcludedChild)));

		Check(!VisitedExcludedChild, "A filtered subtree was still traversed");
		std::erase_if(All, IsModelField);
		Check(All.size() == Filtered.size(), "Filtering changed unrelated vehicle values");

		for (size_t Index = 0; Index < All.size(); ++Index)
		{
			Check(All[Index].Document == Filtered[Index].Document &&
					  All[Index].Address == Filtered[Index].Address &&
					  All[Index].DisplayPath == Filtered[Index].DisplayPath &&
					  All[Index].Value == Filtered[Index].Value &&
					  All[Index].SharedVehicles == Filtered[Index].SharedVehicles,
				  "Filtering changed a repeated/shared field's address or ownership");
		}
	}

	bool IsOfflinePatch(Section const& Node)
	{
		return Node.Name == "offlinePatch";
	}

	bool IsTerrainResistance(VehicleValue const& Field)
	{
		return Field.DisplayPath.ends_with("terrainResistance");
	}

	void TestNativeDefaults()
	{
		Catalog Catalogue = Fixture();
		Vehicle const Vehicle = Catalogue.GetVehicles().front();
		FileSystem::path Folder = Output / "default-fixture";
		FileSystem::create_directories(Folder);
		Bytes Bytes = Catalogue.GetResources().Find(Vehicle.DefinitionPath)->Read();
		DataSection Original = DataSection::Parse(Bytes);
		Original.GetRoot().Child("speedLimits")->Child("forward")->Set("25");
		std::erase_if(Original.GetRoot().Children, IsOfflinePatch);
		Original.SetPacked(true);
		Archive::WriteZip(Folder / "scripts.pkg", {{Vehicle.DefinitionPath, Original.Serialize()}});
		YAML::Node Manifest;
		Manifest["format"] = "OffHangarStudio.Defaults";
		Manifest["schema"] = 1;
		Manifest["archive"] = "scripts.pkg";
		Manifest["bytes"] = FileSystem::file_size(Folder / "scripts.pkg");
		Manifest["sha256"] = FileIO::Sha256File(Folder / "scripts.pkg");
		Manifest["client"] = "fixture";
		YamlFile::Write(Folder / "manifest.yaml", Manifest);
		DefaultResources Defaults(Folder);
		VehicleWorkspace Workspace;
		Workspace.Open(Catalogue, &Defaults, {}, Output / "default-overrides");
		Workspace.Edit(Vehicle, Vehicle.DefinitionPath, {0, 0}, "80");
		Workspace.ResetVehicle(Vehicle);
		DataSection const& Restored = Workspace.Get(Vehicle.DefinitionPath).Current;
		Check(Restored.GetRoot().Child("speedLimits")->Text("forward") == "25",
			  "Native scalar default was not used");
		Check(Restored.GetRoot().Child("offlinePatch")->Text("required") == "1",
			  "Native default reset removed offline patch structure");
		Check(!Restored.IsPacked(), "Native reset replaced the active XML format");
		Check(!Restored.GetRoot().Child("clip"), "Default reset introduced a loading mechanism");
		::Bytes Before = Restored.Serialize();
		Reject(std::bind_front(&VehicleWorkspace::Edit, std::ref(Workspace), std::ref(Vehicle),
							   std::ref(Vehicle.DefinitionPath), NodeAddress{0, 0}, "-5"),
			   "Negative forward speed accepted");
		Check(Workspace.Get(Vehicle.DefinitionPath).Current.Serialize() == Before,
			  "Rejected edit changed cached data");
		std::vector<VehicleValue> Other = Workspace.Values(Vehicle);
		decltype(Other)::iterator Terrain = std::find_if(Other.begin(), Other.end(), IsTerrainResistance);
		Reject(std::bind_front(&VehicleWorkspace::Edit, std::ref(Workspace), std::ref(Vehicle),
							   std::ref(Terrain->Document), std::ref(Terrain->Address), "1 2"),
			   "A vector changed component count");
		Reject(std::bind_front(&VehicleWorkspace::Edit, std::ref(Workspace), std::ref(Vehicle),
							   std::ref(Terrain->Document), std::ref(Terrain->Address), "0 1 2"),
			   "Zero terrain resistance accepted");
		Workspace.SetPriceCurrency(Vehicle, false);
		Workspace.ExportChanges(Output / "currency-only.ohvehicles", &Vehicle);
		VehicleWorkspace Target;
		Target.Open(Catalogue, &Defaults, {}, Output / "currency-target");
		Target.ImportChanges(Output / "currency-only.ohvehicles", &Vehicle);
		Check(!Target.PriceCurrency(Vehicle), "Currency marker did not import");
		Workspace.ResetDocument(Vehicle.DefinitionPath);
		Check(Workspace.Get(Vehicle.DefinitionPath).Current.GetRoot().Child("speedLimits")->Text("forward") ==
				  "40",
			  "XML file reset did not use the patch-aware initial document");
	}

	bool IsClipRate(VehicleValue const& Value)
	{
		return Value.DisplayPath.ends_with("/clip/rate");
	}

	void TestNativeMechanismValues()
	{
		Catalog Catalogue = Fixture();
		Vehicle const& Vehicle = Catalogue.GetVehicles().front();
		DataSection Data = DataSection::Parse(Catalogue.GetResources().Find(Vehicle.DefinitionPath)->Read());
		Section* Gun = Data.GetRoot().Child("turrets0")->Child("turret")->Child("guns")->Child("gun");
		Section Clip;
		Clip.Name = "clip";
		Clip.Children = {Section{"count", "3"}, Section{"rate", "30"}};
		Gun->Children.push_back(Clip);
		Add(Catalogue, Vehicle.DefinitionPath, Data.Xml());
		VehicleWorkspace Workspace;
		FileSystem::path Overrides = Output / "native-mechanism";
		Workspace.Open(Catalogue, nullptr, {}, Overrides);
		std::vector<VehicleValue> Values = Workspace.Values(Vehicle);
		VehicleValue Rate = *std::find_if(Values.begin(), Values.end(), IsClipRate);
		Reject(std::bind_front(&VehicleWorkspace::Edit, std::ref(Workspace), std::ref(Vehicle),
							   std::ref(Rate.Document), std::ref(Rate.Address), "0"),
			   "Zero native firing rate accepted");
		Workspace.Edit(Vehicle, Rate.Document, Rate.Address, "60");
		Check(ParameterDefinitions::Mechanism(Workspace.Get(Vehicle.DefinitionPath).Current) == "magazine",
			  "Editing a native firing rate changed its mechanism");
		FileSystem::path Target = Overrides / TextUtils::Wide(Vehicle.DefinitionPath);
		std::string External = "unrecognized external override";
		FileIO::WriteText(Target, External);
		Reject(
			std::bind_front(&VehicleWorkspace::SaveToGame, std::ref(Workspace), VehicleWorkspace::Progress{}),
			"An unrecognized target override was overwritten");
		Check(FileIO::Read(Target) == Bytes(External.begin(), External.end()),
			  "Rejected save changed the external target");
	}

	static VehicleValue FindNumericField(std::vector<VehicleValue> const& Fields, std::string const& Suffix)
	{
		for (VehicleValue const& Field : Fields)
		{
			if (Field.DisplayPath.ends_with(Suffix))
			{
				return Field;
			}

		}

		throw std::runtime_error("Numeric fixture field missing: " + Suffix);
	}

	static void EditNumericField(VehicleWorkspace& Workspace, Vehicle const& Vehicle,
								 std::vector<VehicleValue> const& Fields, std::string const& Suffix,
								 std::string const& Value)
	{
		VehicleValue Field = FindNumericField(Fields, Suffix);
		Workspace.Edit(Vehicle, Field.Document, Field.Address, Value);
	}

	static std::string ReadFixtureReloadValue(VehicleValue const& Reload, VehicleWorkspace& Source)
	{
		DataSection Data = DataSection::Parse(Source.Document(Reload.Document).Current.Serialize());
		return VehicleWorkspace::Resolve(Data, Reload.Address).Value;
	}

	void TestNumericParameterTypes()
	{
		for (bool Packed : {false, true})
		{
			Catalog Catalogue = Fixture();
			Vehicle const& Vehicle = Catalogue.GetVehicles().front();
			Add(Catalogue, Vehicle.DefinitionPath,
				"<root><hull><maxHealth>1200</maxHealth></hull><chassis><track/></chassis>"
				"<turrets0><turret><guns><gun><reloadTime>10</reloadTime><aimingTime>2</aimingTime>"
				"<rotationSpeed>30</rotationSpeed><maxAmmo>60</maxAmmo><clip><count>3</count><rate>30</rate>"
				"</clip></gun></guns></turret></turrets0><mechanics><first><period>2</period>"
				"<integerOnly>3</integerOnly><curve>1 2 3</curve></first></mechanics></root>");
			DataSection First =
				DataSection::Parse(Catalogue.GetResources().Find(Vehicle.DefinitionPath)->Read());
			Section Engine{"engines", "", {}, {Section{"guns", "", {}, {Section{"torque", "10"}}}}};
			First.GetRoot().Children.push_back(std::move(Engine));
			Add(Catalogue, Vehicle.DefinitionPath, First.Xml());
			Add(Catalogue, Catalogue.GetVehicles().back().DefinitionPath,
				"<root><hull><maxHealth>1200</maxHealth></hull><chassis><track/></chassis>"
				"<turrets0><turret><guns><peer>shared</peer></guns></turret></turrets0>"
				"<engines><engines><torque>10.5</torque></engines></engines>"
				"<mechanics><first><period>2.5</period><curve>1 2.5 3</curve></first>"
				"<second><integerOnly>3.5</integerOnly></second></mechanics></root>");
			Add(Catalogue, "scripts/item_defs/vehicles/ussr/components/guns.xml",
				"<root><shared><peer><reloadTime>9.5</reloadTime><rotationSpeed>31.5</rotationSpeed>"
				"</peer></shared></root>");

			if (Packed)
			{
				for (std::pair<std::string const, Resource>& Pair : Catalogue.GetResources().GetFiles())
				{
					Resource& Resource = Pair.second;

					DataSection Data = DataSection::Parse(Resource.Read());

					for (Property const& Field : Data.Properties())
					{
						if (!Field.Value.empty() &&
							Field.Value.find_first_not_of("0123456789") == Field.Value.npos)
						{
							Field.Node->ValueType = 2;
							Field.Node->Set(Field.Value);
						}

					}

					Data.SetPacked(true);
					Resource.MemoryData = std::make_shared<Bytes const>(Data.Serialize());
				}

			}

			FileSystem::path Root = Output / (Packed ? "numeric-packed" : "numeric-text");
			VehicleWorkspace Workspace;
			Workspace.Open(Catalogue, nullptr, Root / "cache.ohcache", Root / "overrides");
			std::vector<VehicleValue> Fields = Workspace.Values(Vehicle);

			VehicleValue Reload = FindNumericField(Fields, "/reloadTime");
			Check(VehicleWorkspace::Resolve(Workspace.Document(Reload.Document).Current, Reload.Address)
						  .ValueType == (Packed ? 2 : 1),
				  "The numeric fixture has the wrong native storage type");
			EditNumericField(Workspace, Vehicle, Fields, "/reloadTime", "7.25");
			EditNumericField(Workspace, Vehicle, Fields, "/rotationSpeed", "30.5");
			EditNumericField(Workspace, Vehicle, Fields, "/period", "2.25");
			EditNumericField(Workspace, Vehicle, Fields, "/curve", "1 2.25 3");
			ParameterInfo Interval;
			Interval.Transform = ParameterTransform::ShotInterval;
			EditNumericField(Workspace, Vehicle, Fields, "/clip/rate",
							 ParameterDefinitions::StoredValue(Interval, "1.6", "30"));
			EditNumericField(Workspace, Vehicle, Fields, "/aimingTime", "1.75");
			EditNumericField(Workspace, Vehicle, Fields, "/torque", "10.25");

			for (char const* Suffix :
				 {"/maxHealth", "/maxAmmo", "/clip/count", "/integerOnly", "/level", "/price"})
			{
				for (char const* Input : {"2.5", "2.0", "2e0"})
				{
					Reject(std::bind_front(EditNumericField, std::ref(Workspace), std::cref(Vehicle),
										   std::cref(Fields), Suffix, Input),
						   "A discrete parameter accepted a floating-point value");
				}

			}

			for (char const* Input : {"nan", "inf", "7.25oops", "7.25 8", "0", "-1"})
			{
				Reject(std::bind_front(EditNumericField, std::ref(Workspace), std::cref(Vehicle),
									   std::cref(Fields), "/reloadTime", Input),
					   "Invalid reload duration was accepted");
			}

			Reject(std::bind_front(EditNumericField, std::ref(Workspace), std::cref(Vehicle),
								   std::cref(Fields), "/curve", "1 2"),
				   "An inferred real vector changed its shape");
			Reject(std::bind_front(EditNumericField, std::ref(Workspace), std::cref(Vehicle),
								   std::cref(Fields), "/level", "12"),
				   "An unsupported vehicle tier was accepted");
			FileSystem::path Package = Root / "changes.ohvehicles";
			Workspace.ExportChanges(Package, &Vehicle);
			VehicleWorkspace Imported;
			Imported.Open(Catalogue, nullptr, {}, Root / "imported");
			Check(Imported.ImportChanges(Package, &Vehicle) == 7,
				  "Numeric changes did not import completely");
			Check(ReadFixtureReloadValue(Reload, Imported) == "7.25",
				  "A decimal reload was truncated during serialization/import");
			Workspace.ResetVehicle(Vehicle);
			Check(!Workspace.HasPending() &&
					  Workspace.Document(Vehicle.DefinitionPath).Current.Serialize() ==
						  Workspace.Document(Vehicle.DefinitionPath).Initial.Serialize(),
				  "Resetting parameters did not restore their native integer storage");
			Workspace.ImportChanges(Package, &Vehicle);
			Workspace.SaveToGame();
			VehicleWorkspace Restarted;
			Restarted.Open(Catalogue, nullptr, Root / "cache.ohcache", Root / "overrides");
			Check(ReadFixtureReloadValue(Reload, Restarted) == "7.25" && !Restarted.HasPending(),
				  "A promoted numeric value did not survive an applied-cache restart");
			Restarted.Edit(Vehicle, Reload.Document, Reload.Address, "10");
			Check(VehicleWorkspace::Resolve(Restarted.Document(Reload.Document).Current, Reload.Address)
						  .ValueType == (Packed ? 2 : 1),
				  "Returning to a whole number lost the native storage format");
			Restarted.ResetAll();
		}
	}

	bool MatchesPresentedParameter(std::string const& Suffix, std::string const& Category,
								   std::string const& Value, ParameterInfo const& Info)
	{
		return Info.Field.DisplayPath.ends_with(Suffix) && Info.Category == Category &&
			   Info.Field.Value == Value;
	}

	static bool HasPresentedParameter(std::vector<ParameterInfo> const& Fields, std::string const& Suffix,
									  std::string const& Category, std::string const& Value)
	{
		return std::any_of(Fields.begin(), Fields.end(),
						   std::bind_front(MatchesPresentedParameter, std::cref(Suffix), std::cref(Category),
										   std::cref(Value)));
	}

	void TestParameterPresentation()
	{
		ParameterInfo Interval;
		Interval.Transform = ParameterTransform::ShotInterval;
		Check(ParameterDefinitions::DisplayValue(Interval, "30") == "2",
			  "Native rate is not displayed as seconds");
		Check(ParameterDefinitions::StoredValue(Interval, "0.5", "30") == "120",
			  "Short reload did not convert to the native rate");
		Reject(std::bind_front(&ParameterDefinitions::StoredValue, std::ref(Interval), "0", "30"),
			   "A zero firing interval was accepted");
		ParameterInfo Depression;
		Depression.Transform = ParameterTransform::PitchAngles;
		Depression.Components = {1, 5};
		Check(ParameterDefinitions::StoredValue(Depression, "7", "0 5 0.5 1 1 5") == "0 7 0.5 1 1 7",
			  "Depression changed coordinates or other angle groups");
		ParameterInfo Elevation = Depression;
		Elevation.InvertAngleSign = true;
		Elevation.Components = {1, 3};
		Check(ParameterDefinitions::StoredValue(Elevation, "20", "0 -15 1 -15") == "0 -20 1 -20",
			  "Elevation did not preserve its native sign");
		ParameterInfo Restricted = Depression;
		Restricted.Components = {1, 3};
		Check(ParameterDefinitions::DisplayValue(Restricted, "0 -3 1 -3") == "-3",
			  "A restricted negative depression was displayed with the opposite meaning");
		Check(ParameterDefinitions::StoredValue(Restricted, "-5", "0 -3 1 -3") == "0 -5 1 -5",
			  "Restricted negative depression could not be edited without reversing its sign");
		ParameterInfo Automatic;
		Automatic.Transform = ParameterTransform::TotalReload;
		Check(ParameterDefinitions::DisplayValue(Automatic, "7 8 10") == "25",
			  "Total autoreload duration is incorrect");
		Check(ParameterDefinitions::StoredValue(Automatic, "50", "7 8 10") == "14 16 20",
			  "Total reload did not preserve per-round ratios");
		Catalog Catalogue = Fixture();
		Vehicle const& Vehicle = Catalogue.GetVehicles().front();
		Add(Catalogue, Vehicle.DefinitionPath,
			"<root><mechanics><stanceDance><passiveTurboEnginePowerBonus>0.25</passiveTurboEnginePowerBonus>"
			"<activeFightReloadSpdBonus>0.2</activeFightReloadSpdBonus>"
			"<activeTurboRotationSpeedDebuff>0.15</activeTurboRotationSpeedDebuff></stanceDance>"
			"<concentrationMode><modifiers><mul><name>dynAttrs/engine/power</name><value>1.1</value></mul>"
			"<mul><name>dynAttrs/gun/aimingTime</name><value>0.3</value></mul></modifiers></"
			"concentrationMode>"
			"</mechanics></root>");
		VehicleWorkspace Workspace;
		Workspace.Open(Catalogue, nullptr, {}, Output / "mechanic-categories");
		FileSystem::path Config =
			FileSystem::path(OHEDITOR_SOURCE_DIRECTORY) / "assets/Config/parameters.yaml";
		ParameterDefinitions Definitions(Config);
		std::vector<ParameterInfo> Fields = Definitions.Build(Workspace, Vehicle, false);

		Check(HasPresentedParameter(Fields, "/passiveTurboEnginePowerBonus", "engine", "0.25") &&
				  HasPresentedParameter(Fields, "/activeFightReloadSpdBonus", "gun", "0.2") &&
				  HasPresentedParameter(Fields, "/activeTurboRotationSpeedDebuff", "chassis", "0.15"),
			  "A multi-component mechanic was grouped entirely under its root category");
		Check(HasPresentedParameter(Fields, "/value", "engine", "1.1") &&
				  HasPresentedParameter(Fields, "/value", "gun", "0.3"),
			  "Modifier targets did not determine their component categories");
		FileSystem::path StandaloneConfig = Output / "no-evidence/parameters.yaml";
		FileIO::Write(StandaloneConfig, FileIO::Read(Config));
		ParameterDefinitions NoEvidence(StandaloneConfig);
		Check(!NoEvidence.Classify(Vehicle).HiddenByDefault,
			  "Missing optional publication metadata hid a normal vehicle");
	}

	void TestSevenVersusSevenRentals()
	{
		ParameterDefinitions Definitions(FileSystem::path(OHEDITOR_SOURCE_DIRECTORY) /
										 "assets/Config/parameters.yaml");
		Catalog Catalogue = Fixture();
		Vehicle Vehicle = Catalogue.GetVehicles().front();

		for (char const* Model : {"A_7x7", "7X7_A_copy", "A_7x7_extra"})
		{
			Vehicle.Model = Model;
			Vehicle.Name = "ussr:" + Vehicle.Model;
			VehicleCategory Category = Definitions.Classify(Vehicle);
			Check(Category.Kind == "unavailable" && Category.HiddenByDefault &&
					  Category.Availability == "rental",
				  "A 7v7 rental required a base model or a catalogue to be recognized");
		}

		Vehicle.Name = "sweden:S28_UDES_15_16_7x7";
		Vehicle.Model = "S28_UDES_15_16_7x7";
		Check(Definitions.Classify(Vehicle).HiddenByDefault,
			  "Public catalogue evidence exposed a 7v7 rental copy");
	}

	int ReadFixtureTier(std::map<std::string, size_t>& TierReads, Vehicle const* Base, Vehicle const& Vehicle)
	{
		++TierReads[Vehicle.Name];
		return Vehicle.Name == Base->Name ? 7 : Vehicle.Tier;
	}

	void TestVehicleModesAndFilters()
	{
		Catalog Catalogue;
		std::string Folder = std::string("scripts/item_defs/vehicles/sweden/");
		Add(Catalogue, Folder + "list.xml",
			"<root><S10_Strv_103_0_Series><id>17</id><level>9</level><price>3600000</price>"
			"<userString>Strv 1030</userString><tags>AT-SPG</tags></S10_Strv_103_0_Series>"
			"<S10_Strv_103_0_Series_FL><id>212</id><level>9</level><price>1</price>"
			"<userString>Strv 1030 FL</userString><tags>AT-SPG</tags></S10_Strv_103_0_Series_FL>"
			"<S11_Strv_103B><id>18</id><level>10</level><price>6100000</price>"
			"<userString>Strv 103B</userString><tags>AT-SPG</tags></S11_Strv_103B>"
			"<S11_extra><id>213</id><level>10</level><price>100</price>"
			"<userString>Strv 103B Other</userString><tags>AT-SPG</tags></S11_extra>"
			"<S22_Strv_S1><id>22</id><level>8</level><price>1000<gold/></price>"
			"<userString>Strv S1</userString><tags>AT-SPG premium</tags></S22_Strv_S1></root>");
		std::string Definition =
			"<root><hull><maxHealth>1000</maxHealth></hull><chassis><track/></chassis></root>";

		for (char const* Model :
			 {"S10_Strv_103_0_Series", "S10_Strv_103_0_Series_FL", "S11_Strv_103B", "S11_extra",
			  "S22_Strv_S1", "S10_Strv_103_0_Series_FL_siege_mode", "S11_Strv_103B_siege_mode",
			  "S22_Strv_S1_siege_mode", "Missing_siege_mode", "Unknown_test"})
		{
			Add(Catalogue, Folder + Model + ".xml", Definition);
		}

		Catalogue.Rebuild();
		ParameterDefinitions Rules(FileSystem::path(OHEDITOR_SOURCE_DIRECTORY) /
								   "assets/Config/parameters.yaml");

		for (char const* Model : {"S11_Strv_103B", "S10_Strv_103_0_Series_FL", "S22_Strv_S1"})
		{
			::Vehicle const* Base = Catalogue.ByName("sweden:" + std::string(Model));
			Vehicle const* Mode = Catalogue.ByName(Base->Name + "_siege_mode");
			Check(Mode && Catalogue.ModeBase(*Mode) == Base &&
					  Mode->DisplayName == Base->DisplayName + " Siege Mode",
				  "A mode has the wrong base or display caption");
			Check(Mode->Model == std::string(Model) + "_siege_mode" && !Mode->Listed && !Mode->TypeCd &&
					  Catalogue.GetResources().Find(Mode->DefinitionPath)->Read() ==
						  Bytes(Definition.begin(), Definition.end()),
				  "Presenting a mode changed its native identity or data");
			VehicleCategory Category = Rules.Classify(*Mode, nullptr, &Catalogue);
			DataSection List = DataSection::Parse(Catalogue.GetResources().Find(Base->ListPath)->Read());
			VehicleCategory BaseCategory =
				Rules.Classify(*Base, List.GetRoot().Child(Base->Model), &Catalogue);
			Check(Category.Kind == BaseCategory.Kind &&
					  Category.HiddenByDefault == BaseCategory.HiddenByDefault,
				  "A mode did not inherit the base vehicle's acquisition category");
		}

		Vehicle const* Rental = Catalogue.ByName("sweden:S10_Strv_103_0_Series_FL_siege_mode");

		for (Vehicle const* Vehicle :
			 {Rental, Catalogue.ByName("sweden:Missing_siege_mode"), Catalogue.ByName("sweden:Unknown_test")})
		{
			VehicleCategory Category = Rules.Classify(*Vehicle, nullptr, &Catalogue);
			Check(Category.Kind == "unavailable" && Category.MatchesFilter("unavailable"),
				  "An unavailable definition is missing from the combined filter");
			for (char const* Filter : {"", "gold", "silver", "reward"})
			{
				Check(!Category.MatchesFilter(Filter), "An unavailable vehicle leaked into a normal filter");
			}

		}

		::Vehicle const* Base = Catalogue.ByName("sweden:S11_Strv_103B");
		Vehicle const* Mode = Catalogue.ByName(Base->Name + "_siege_mode");
		Vehicle const* GoldMode = Catalogue.ByName("sweden:S22_Strv_S1_siege_mode");
		Check(Rules.Classify(*GoldMode, nullptr, &Catalogue).MatchesFilter("gold"),
			  "A gold vehicle mode did not inherit its base price category");
		DataSection EditedList = DataSection::Parse(Catalogue.GetResources().Find(Base->ListPath)->Read());
		Section* EditedMetadata = EditedList.GetRoot().Child(Base->Model);
		EditedMetadata->Child("price")->Children.push_back(Section{"gold", ""});
		Check(Rules.Classify(*Mode, EditedMetadata, &Catalogue).MatchesFilter("gold"),
			  "A mode did not follow its base vehicle's current edited metadata");
		VehicleWorkspace FilterWorkspace;
		FilterWorkspace.Open(Catalogue, nullptr, {}, Output / "filter-overrides");
		VehicleListIndex Listings;
		Listings.Refresh(Catalogue, FilterWorkspace, Rules);
		VehicleFilter Filter;
		std::vector<size_t> Visible = Listings.Select(Filter);
		Check(std::find(Visible.begin(), Visible.end(), size_t(Rental - Catalogue.GetVehicles().data())) ==
				  Visible.end(),
			  "Unavailable mode leaked into shared default filters");
		Filter.Kind = "gold";
		Filter.Nation = 8;
		Filter.Class = 4;
		Filter.Tier = 8;
		std::vector<size_t> Gold = Listings.Select(Filter);
		Check(Gold.size() == 2 && Gold[1] == size_t(GoldMode - Catalogue.GetVehicles().data()),
			  "Shared vehicle filters lost nation, class, tier or mode adjacency");
		Filter.Kind = "unavailable";
		Filter.Tier = 9;
		std::vector<size_t> Rentals = Listings.Select(Filter);
		Check(Rentals.size() == 2 && Rentals[1] == size_t(Rental - Catalogue.GetVehicles().data()),
			  "Shared unavailable filter differs from parameter classification");
		Filter.Kind = "";
		Filter.Tier = 0;
		Filter.Class = 0;
		Filter.Search = "Strv 103B";

		for (int Order : {0, 1, 2})
		{
			Filter.Order = Order;
			std::vector<size_t> Rows = Listings.Select(Filter);
			decltype(Rows)::iterator Parent =
				std::find(Rows.begin(), Rows.end(), size_t(Base - Catalogue.GetVehicles().data()));
			Check(Parent != Rows.end() && Parent + 1 != Rows.end() &&
					  *(Parent + 1) == size_t(Mode - Catalogue.GetVehicles().data()),
				  "Shared sort detached a mode from its parent");
		}

		for (int Order : {0, 1, 2})
		{
			std::vector<size_t> Rows = Catalogue.Search("");
			std::map<std::string, size_t> TierReads;

			Catalogue.SortForDisplay(Rows, Order,
									 std::bind_front(ReadFixtureTier, std::ref(TierReads), Base));

			if (!Order)
			{
				Check(TierReads.empty(), "Name sorting unnecessarily read vehicle metadata");
			}
			else
			{
				for (const std::pair<std::string const, unsigned long long>& Pair : TierReads)
				{
					unsigned const long long& Reads = Pair.second;

					Check(Reads == 1, "Tier sorting read the same family metadata more than once");
				}

			}

			decltype(Rows)::iterator Parent =
				std::find(Rows.begin(), Rows.end(), size_t(Base - Catalogue.GetVehicles().data()));
			Check(Parent + 1 != Rows.end() && *(Parent + 1) == size_t(Mode - Catalogue.GetVehicles().data()),
				  "A mode did not stay immediately below its base when sorting");
		}
	}

	template <class Resource> void ConstructFixtureResource(FileSystem::path const& Path)
	{
		Resource Instance(Path);
	}

	void TestBaselineImport()
	{
		FileSystem::path Root = Output / "baseline-import";
		std::string Xml = "<root><value>1</value></root>";
		Bytes Data(Xml.begin(), Xml.end());
		std::vector<std::pair<std::string, Bytes>> Entries{{"scripts/item_defs/vehicles/ussr/list.xml", Data},
														   {"scripts/item_defs/vehicles/usa/list.xml", Data}};
		for (int Index = 0; Index < 55; ++Index)
		{
			Entries.emplace_back("scripts/item_defs/vehicles/ussr/fixture" + std::to_string(Index) + ".xml",
								 Data);
		}

		FileSystem::path Source = Root / "input/scripts.pkg";
		FileSystem::path Target = Root / "editor/script.pkg";
		Archive::WriteZip(Source, Entries);
		DefaultResources::Install(Source, Target);
		Check(FileIO::Read(Source) == FileIO::Read(Target), "Baseline import did not preserve archive bytes");
		DefaultResources Installed(Target);
		Check(Installed.Count() == Entries.size(), "Imported defaults cannot be reopened");
		FileIO::WriteText(Target, "tampered");
		Reject(std::bind_front(ConstructFixtureResource<DefaultResources>, std::cref(Target)),
			   "Tampered user defaults passed integrity validation");
		FileSystem::path Mod = Root / "mod.pkg";
		Archive::WriteZip(Mod, {{"scripts/item_defs/vehicles/ussr/fixture.xml", Data}});
		Reject(std::bind_front(DefaultResources::Install, std::cref(Mod), Root / "wrong/script.pkg"),
			   "A vehicle Mod was accepted as a complete native baseline");
	}

	void FailCacheInvalidation(std::string const&)
	{
		throw std::runtime_error("Injected failure");
	}

	void OverwriteCacheDuringRefresh(FileSystem::path const& Path, Bytes const& External, std::string const&)
	{
		FileIO::Write(Path, External);
	}

	void RecordCacheStage(std::vector<std::string>& Progress, std::string const& Stage)
	{
		Progress.push_back(Stage);
	}

	void TestCacheInvalidation()
	{
		for (std::vector<unsigned char> const& Initial :
			 {GameCacheFixture("previous cache"), Bytes{'b', 'a', 'd'}, Bytes{}})
		{
			FileSystem::path Root = Output / ("cache-invalidation-" + std::to_string(Initial.size()));
			FileIO::Write(Root / "data.wgpdc", Initial);
			FileIO::WriteText(Root / "unrelated.bin", "preserved data");
			GameDataCache Cache(Root);
			std::vector<std::string> Progress;
			Check(Cache.Refresh(std::bind_front(RecordCacheStage, std::ref(Progress))).Method ==
					  GameCacheMethod::Invalidated,
				  "Offline cache invalidation was not used");
			Check(!FileSystem::exists(Root / "data.wgpdc"), "Stale cache was not removed");
			Check(Progress == std::vector<std::string>{"cache.invalidate"},
				  "Cache invalidation did not report its stage");
			Check(!FileSystem::exists(Root / "win64") && !FileSystem::exists(Root / "editor"),
				  "Cache invalidation required or created a game process profile");
			Bytes Unrelated = FileIO::Read(Root / "unrelated.bin");
			Check(std::string(Unrelated.begin(), Unrelated.end()) == "preserved data",
				  "Cache invalidation changed an unrelated file");
			Cache.Restore();
			Check(FileIO::Read(Root / "data.wgpdc") == Initial,
				  "Cache rollback did not restore original bytes");
			Cache.Restore();
			Check(FileIO::Read(Root / "data.wgpdc") == Initial,
				  "Repeated rollback changed the original cache");
		}

		FileSystem::path MissingRoot = Output / "cache-already-absent";
		GameDataCache Missing(MissingRoot);
		Check(Missing.Refresh().Method == GameCacheMethod::Invalidated,
			  "An already absent cache was not acknowledged");
		Check(Missing.Refresh().Method == GameCacheMethod::Invalidated, "Repeated cache invalidation failed");
		Missing.Restore();
		Check(!FileSystem::exists(MissingRoot), "Handling an absent cache created files or directories");
		GameDataCache NoGame(FileSystem::path{});
		Check(NoGame.Refresh().Method == GameCacheMethod::Unchanged,
			  "An empty game root affected the current directory");
		FileSystem::path Root = Output / "cache-conflicts";
		FileSystem::path Path = Root / "data.wgpdc";
		Bytes Initial = GameCacheFixture("initial cache");
		Bytes External = GameCacheFixture("external cache");
		FileIO::Write(Path, Initial);
		GameDataCache Cache(Root);
		Reject(std::bind_front(&GameDataCache::Refresh, std::ref(Cache), FailCacheInvalidation),
			   "Progress failure was ignored");
		Check(FileIO::Read(Path) == Initial, "A failure before invalidation changed the cache");
		Reject(std::bind_front(
				   &GameDataCache::Refresh, std::ref(Cache),
				   std::bind_front(OverwriteCacheDuringRefresh, std::cref(Path), std::cref(External))),
			   "An external change made during progress reporting was deleted");
		Check(FileIO::Read(Path) == External, "An external cache change was lost");
		FileIO::Write(Path, Initial);
		HANDLE Locked = CreateFileW(Path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
									FILE_ATTRIBUTE_NORMAL, nullptr);
		Check(Locked != INVALID_HANDLE_VALUE, "Cannot lock cache after taking its preimage");

		try
		{
			Reject(std::bind_front(&GameDataCache::Refresh, std::ref(Cache),
								   std::function<void(std::string const&)>{}),
				   "A lock acquired after the snapshot was ignored");
			Check(FileIO::Read(Path) == Initial, "An unsuccessful deletion damaged the cache");
		}
		catch (...)
		{
			CloseHandle(Locked);
			throw;
		}

		CloseHandle(Locked);
		Cache.Refresh();
		FileIO::Write(Path, External);
		Reject(std::bind_front(&GameDataCache::Restore, std::ref(Cache)),
			   "Rollback overwrote a newly created external cache");
		Check(FileIO::Read(Path) == External, "Rollback lost external cache bytes");
		Check(SetFileAttributesW(Path.c_str(), FILE_ATTRIBUTE_READONLY), "Cannot mark cache read-only");

		try
		{
			Reject(std::bind_front(ConstructFixtureResource<GameDataCache>, std::cref(Root)),
				   "A read-only cache passed preflight");
		}
		catch (...)
		{
			SetFileAttributesW(Path.c_str(), FILE_ATTRIBUTE_NORMAL);
			throw;
		}

		SetFileAttributesW(Path.c_str(), FILE_ATTRIBUTE_NORMAL);
		FileSystem::path DirectoryRoot = Output / "cache-is-directory";
		FileSystem::create_directories(DirectoryRoot / "data.wgpdc");
		Reject(std::bind_front(ConstructFixtureResource<GameDataCache>, std::cref(DirectoryRoot)),
			   "A directory was accepted as the cache");
		Check(FileSystem::is_directory(DirectoryRoot / "data.wgpdc"), "The cache directory was removed");
		Bytes Data = Pickle::Write(Value::FromBytes("bounded string"));
		Reject(std::bind_front(&Pickle::Read, std::ref(Data), 2),
			   "Pickle parser ignored its configured string bound");
		Check(Pickle::Read(Data, 32)->Text == "bounded string",
			  "Configured pickle string bound rejected valid data");
	}

	static void FailAfterCacheRefresh(std::string const& Stage, size_t, size_t)
	{
		if (Stage == "finalize")
		{
			throw std::runtime_error("Injected finalization failure after cache refresh");
		}
	}

	void TestCacheRollbackAfterFinalizationFailure()
	{
		Catalog Catalogue = Fixture();
		FileSystem::path Root = Output / "cache-finalization-rollback";
		Catalogue.GetResources().SetGameRoot(Root);
		Vehicle const& Vehicle = Catalogue.GetVehicles().front();
		FileSystem::path Target = Root / "res_mods/current" / TextUtils::Wide(Vehicle.DefinitionPath);
		Bytes InitialXml = Catalogue.GetResources().Find(Vehicle.DefinitionPath)->Read();
		FileIO::Write(Target, InitialXml);
		Bytes InitialCache = GameCacheFixture("cache before apply");
		FileIO::Write(Root / "data.wgpdc", InitialCache);
		VehicleWorkspace Workspace;
		Workspace.Open(Catalogue, nullptr, Root / "editor/workspace.ohcache", Root / "res_mods/current");
		Workspace.Edit(Vehicle, Vehicle.DefinitionPath, {0, 0}, "65");
		Reject(std::bind_front(&VehicleWorkspace::SaveToGame, std::ref(Workspace),
							   std::ref(FailAfterCacheRefresh)),
			   "Finalization failure was ignored");
		Check(FileIO::Read(Target) == InitialXml && FileIO::Read(Root / "data.wgpdc") == InitialCache &&
				  Workspace.HasPending() && !Workspace.AppliedCount(),
			  "Application failure restored XML but lost its matching cache preimage");
		Workspace.SaveToGame();
		Bytes AppliedXml = FileIO::Read(Target);
		Bytes RebuiltCache = GameCacheFixture("cache matching applied XML");
		FileIO::Write(Root / "data.wgpdc", RebuiltCache);
		Reject(std::bind_front(&VehicleWorkspace::ResetAll, std::ref(Workspace),
							   std::ref(FailAfterCacheRefresh)),
			   "Reset finalization failure was ignored");
		Check(FileIO::Read(Target) == AppliedXml && FileIO::Read(Root / "data.wgpdc") == RebuiltCache &&
				  Workspace.AppliedCount() == 1,
			  "Reset failure did not retain matching applied XML, cache and rollback ledger");
		Workspace.ResetAll();
		Check(FileIO::Read(Target) == InitialXml, "Reset could not complete after a finalization failure");
		GameDataCache Concurrent(Root);
		Bytes External = GameCacheFixture("external writer");
		FileIO::Write(Root / "data.wgpdc", External);
		Reject(std::bind_front(&GameDataCache::Refresh, std::ref(Concurrent),
							   std::function<void(std::string const&)>{}),
			   "An external cache change was overwritten");
		Check(FileIO::Read(Root / "data.wgpdc") == External, "External cache bytes changed");
	}

	static void RecordApplyProgress(std::vector<std::string>& Stages, size_t& LastCompleted,
									std::string const& Stage, size_t Completed, size_t Total)
	{
		Check(Completed >= LastCompleted && Completed <= Total, "Apply progress moved backwards");
		LastCompleted = Completed;
		Stages.push_back(Stage);
	}

	void TestGameCacheRefresh()
	{
		Catalog Catalogue = Fixture();
		FileSystem::path Root = Output / "game-cache-refresh";
		// A cache refresh must work without a runnable client or any game scripts.
		FileIO::WriteText(Root / "win64/WorldOfTanks.exe", "This fixture must never be executed");
		FileSystem::path Overrides = Root / "res_mods/current";
		FileSystem::path Cache = Root / "editor/workspace.ohcache";
		Catalogue.GetResources().SetGameRoot(Root);
		Vehicle const& Vehicle = Catalogue.GetVehicles().front();
		FileSystem::path Target = Overrides / TextUtils::Wide(Vehicle.DefinitionPath);
		::Bytes Before = Catalogue.GetResources().Find(Vehicle.DefinitionPath)->Read();
		FileIO::Write(Target, Before);
		VehicleWorkspace Workspace;
		Workspace.Open(Catalogue, nullptr, Cache, Overrides);
		Workspace.Edit(Vehicle, Vehicle.DefinitionPath, {0, 0}, "65");
		FileIO::Write(Root / "data.wgpdc", GameCacheFixture());
		HANDLE Locked = CreateFileW((Root / "data.wgpdc").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
									OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		Check(Locked != INVALID_HANDLE_VALUE, "Cannot lock the fixture game cache");

		try
		{
			Reject(std::bind_front(&VehicleWorkspace::SaveToGame, std::ref(Workspace),
								   VehicleWorkspace::Progress{}),
				   "An unrefreshable game cache was reported as applied");
			Check(FileIO::Read(Target) == Before && Workspace.HasPending() && !Workspace.AppliedCount(),
				  "Cache refresh failure did not roll back game files and preserve pending edits");
		}
		catch (...)
		{
			CloseHandle(Locked);
			throw;
		}

		CloseHandle(Locked);
		std::vector<std::string> Stages;
		size_t LastCompleted{};

		Workspace.SaveToGame(std::bind_front(RecordApplyProgress, std::ref(Stages), std::ref(LastCompleted)));
		Check(!FileSystem::exists(Root / "data.wgpdc"), "Application retained the stale game cache");
		Check(Workspace.LastCacheRefresh().Method == GameCacheMethod::Invalidated,
			  "Vehicle application did not invalidate the game cache");
		Check(std::find(Stages.begin(), Stages.end(), "cache.invalidate") != Stages.end(),
			  "Cache invalidation did not report progress");
		Check(!Workspace.HasPending() && Workspace.AppliedCount() == 1 && Stages.back() == "done",
			  "Successful application did not finish its ledger and progress");
		FileIO::Write(Root / "data.wgpdc", GameCacheFixture("cache rebuilt by game after applying"));
		Locked = CreateFileW((Root / "data.wgpdc").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
							 OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		Bytes AppliedBytes = FileIO::Read(Target);

		try
		{
			Reject(std::bind_front(&VehicleWorkspace::ResetAll, std::ref(Workspace),
								   VehicleWorkspace::Progress{}),
				   "Reset accepted a stale locked game cache");
			Check(FileIO::Read(Target) == AppliedBytes && Workspace.AppliedCount() == 1,
				  "Failed reset lost its applied files or rollback ledger");
		}
		catch (...)
		{
			CloseHandle(Locked);
			throw;
		}

		CloseHandle(Locked);
		VehicleWorkspace Restarted;
		Restarted.Open(Catalogue, nullptr, Cache, Overrides);
		LastCompleted = 0;
		Restarted.ResetAll(std::bind_front(RecordApplyProgress, std::ref(Stages), std::ref(LastCompleted)));
		Check(FileIO::Read(Target) == Before && !FileSystem::exists(Root / "data.wgpdc") &&
				  !FileSystem::exists(Cache) && Stages.back() == "done",
			  "Reset after restart did not restore XML and invalidate the regenerated cache");
		FileIO::Write(Root / "data.wgpdc", GameCacheFixture("cache after reset"));
		Bytes UntouchedCache = FileIO::Read(Root / "data.wgpdc");
		Restarted.SaveToGame();
		Check(FileIO::Read(Root / "data.wgpdc") == UntouchedCache,
			  "Applying no modifications unnecessarily invalidated the cache");
		Restarted.Edit(Vehicle, Vehicle.DefinitionPath, {0, 0}, "75");
		Restarted.SaveToGame();
		Check(!FileSystem::exists(Root / "data.wgpdc"), "Repeated application kept a stale game cache");
		Restarted.ResetAll();
	}

	bool IsEnginePower(VehicleValue const& Field)
	{
		return Field.DisplayPath.ends_with("/engineA/power");
	}

	void TestInterruptedWrites()
	{
		Catalog Catalogue = Fixture();
		Vehicle const& Vehicle = Catalogue.GetVehicles().front();
		FileSystem::path Root = Output / "interrupted", Cache = Root / "Cache/working.ohcache";
		FileSystem::path Overrides = Root / "game";
		::Bytes Before = Catalogue.GetResources().Find(Vehicle.DefinitionPath)->Read();
		FileIO::Write(Overrides / TextUtils::Wide(Vehicle.DefinitionPath), Before);
		VehicleWorkspace Workspace;
		Workspace.Open(Catalogue, nullptr, Cache, Overrides);
		Workspace.Edit(Vehicle, Vehicle.DefinitionPath, {0, 0}, "60");
		std::vector<VehicleValue> Fields = Workspace.Values(Vehicle);
		VehicleValue Power = *std::find_if(Fields.begin(), Fields.end(), IsEnginePower);
		Workspace.Edit(Vehicle, Power.Document, Power.Address, "700");
		Workspace.SaveToGame();
		// Simulate termination after journaling all writes but before one replacement.
		YAML::Node SaveManifest = ReadManifest(Cache, "workspace.yaml");
		SaveManifest["apply_in_progress"] = true;
		RewriteManifest(Cache, "workspace.yaml", SaveManifest);
		FileSystem::remove(Overrides / TextUtils::Wide(Power.Document));
		VehicleWorkspace ResumeSave;
		ResumeSave.Open(Catalogue, nullptr, Cache, Overrides);
		Check(!ResumeSave.HasPending(), "An interrupted application restored unapplied drafts");
		Reject(std::bind_front(&VehicleWorkspace::SaveToGame, std::ref(ResumeSave),
							   VehicleWorkspace::Progress{}),
			   "An incomplete application allowed another write");
		ResumeSave.ResetAll();
		ResumeSave.Edit(Vehicle, Vehicle.DefinitionPath, {0, 0}, "60");
		ResumeSave.Edit(Vehicle, Power.Document, Power.Address, "700");
		ResumeSave.SaveToGame();
		ResumeSave.Edit(Vehicle, Vehicle.DefinitionPath, {0, 0}, "80");
		ResumeSave.SaveToGame();
		// Simulate termination after restoring just one file during global reset.
		YAML::Node Manifest = ReadManifest(Cache, "workspace.yaml");
		Manifest["reset_in_progress"] = true;
		RewriteManifest(Cache, "workspace.yaml", Manifest);
		FileIO::Write(Overrides / TextUtils::Wide(Vehicle.DefinitionPath), Before);
		VehicleWorkspace ResumeReset;
		ResumeReset.Open(Catalogue, nullptr, Cache, Overrides);
		Reject(std::bind_front(&VehicleWorkspace::SaveToGame, std::ref(ResumeReset),
							   VehicleWorkspace::Progress{}),
			   "Saving during an interrupted reset was accepted");
		ResumeReset.ResetAll();
		Check(FileIO::Read(Overrides / TextUtils::Wide(Vehicle.DefinitionPath)) == Before &&
				  !FileSystem::exists(Overrides / TextUtils::Wide(Power.Document)),
			  "Interrupted reset could not complete");
	}

	static void CheckInvalidChangePackage(YAML::Node const& Original, FileSystem::path const& Package,
										  VehicleWorkspace& Target, Vehicle const& Vehicle,
										  Bytes const& Initial, void (*Mutate)(YAML::Node))
	{
		YAML::Node Manifest = YAML::Clone(Original);
		Mutate(Manifest);
		RewriteManifest(Package, "vehicle-changes.yaml", Manifest);
		Reject(
			std::bind_front(&VehicleWorkspace::ImportChanges, std::ref(Target), std::ref(Package), &Vehicle),
			"Invalid package accepted");
		Check(Target.Get(Vehicle.DefinitionPath).Current.Serialize() == Initial,
			  "Invalid package changed working data");
	}

	void DuplicateVehicleChange(YAML::Node Manifest)
	{
		Manifest["vehicles"].push_back(YAML::Clone(Manifest["vehicles"][0]));
	}

	void SetInvalidChangeSchema(YAML::Node Manifest)
	{
		Manifest["schema"] = 999;
	}

	void SetInvalidDocumentPath(YAML::Node Manifest)
	{
		Manifest["vehicles"][0]["values"][0]["document"] = "../escape.xml";
	}

	void SetInvalidNegativeValue(YAML::Node Manifest)
	{
		Manifest["vehicles"][0]["values"][0]["after"] = "-8";
	}

	void SetInvalidNodeAddress(YAML::Node Manifest)
	{
		Manifest["vehicles"][0]["values"][0]["address"][0]["name"] = "clip";
	}

	void SetInvalidNonFiniteValue(YAML::Node Manifest)
	{
		Manifest["vehicles"][0]["values"][0]["after"] = "nan";
	}

	void SetInvalidVehicleNation(YAML::Node Manifest)
	{
		Manifest["vehicles"][0]["nation"] = "germany";
	}

	void SetInvalidVehicleType(YAML::Node Manifest)
	{
		Manifest["vehicles"][0]["type_cd"] = 1;
	}

	void TestInvalidPackages()
	{
		Catalog Catalogue = Fixture();
		Vehicle const& Vehicle = Catalogue.GetVehicles().front();
		VehicleWorkspace Workspace;
		Workspace.Open(Catalogue, nullptr, {}, Output / "invalid-import");
		Workspace.Edit(Vehicle, Vehicle.DefinitionPath, {0, 0}, "65");
		FileSystem::path Package = Output / "validate.ohvehicles";
		Workspace.ExportChanges(Package, &Vehicle);
		YAML::Node Original = ReadManifest(Package, "vehicle-changes.yaml");
		VehicleWorkspace Target;
		Target.Open(Catalogue, nullptr, {}, Output / "import-validation-target");
		Bytes Initial = Target.Document(Vehicle.DefinitionPath).Current.Serialize();

		CheckInvalidChangePackage(Original, Package, Target, Vehicle, Initial, SetInvalidChangeSchema);
		CheckInvalidChangePackage(Original, Package, Target, Vehicle, Initial, SetInvalidVehicleType);
		CheckInvalidChangePackage(Original, Package, Target, Vehicle, Initial, SetInvalidVehicleNation);
		CheckInvalidChangePackage(Original, Package, Target, Vehicle, Initial, SetInvalidDocumentPath);
		CheckInvalidChangePackage(Original, Package, Target, Vehicle, Initial, SetInvalidNodeAddress);
		CheckInvalidChangePackage(Original, Package, Target, Vehicle, Initial, SetInvalidNegativeValue);
		CheckInvalidChangePackage(Original, Package, Target, Vehicle, Initial, SetInvalidNonFiniteValue);
		CheckInvalidChangePackage(Original, Package, Target, Vehicle, Initial, DuplicateVehicleChange);
		FileIO::WriteText(Package, "invalid ZIP");
		Reject(
			std::bind_front(&VehicleWorkspace::ImportChanges, std::ref(Target), std::ref(Package), &Vehicle),
			"A non-ZIP package was accepted");
		::Vehicle Copy = Vehicle;
		Copy.Model += "_R";
		ParameterDefinitions Definitions(FileSystem::path(OHEDITOR_SOURCE_DIRECTORY) /
										 "assets/Config/parameters.yaml");
		Check(Definitions.Classify(Copy).Kind == "unavailable" && Definitions.Classify(Copy).HiddenByDefault,
			  "Rental copies are not hidden by default");
		Copy.Model = "A_bob";
		Check(Definitions.Classify(Copy).Kind == "unavailable" && Definitions.Classify(Copy).HiddenByDefault,
			  "Bob copies are not hidden by default");
		Copy.Model = "A_test";
		Check(Definitions.Classify(Copy).HiddenByDefault, "Test copies are not hidden by default");
	}

	bool IsDraftEntry(ZipEntry const& Entry)
	{
		return Entry.Name.starts_with("draft/");
	}

	void TestPendingLifetime()
	{
		Catalog Catalogue = Fixture();
		Vehicle const& Vehicle = Catalogue.GetVehicles().front();
		FileSystem::path Cache = Output / "pending-lifetime/cache.ohcache";
		FileSystem::path Overrides = Output / "pending-lifetime/game";
		VehicleWorkspace Workspace;
		Workspace.Open(Catalogue, nullptr, Cache, Overrides);
		Workspace.Edit(Vehicle, Vehicle.DefinitionPath, {0, 0}, "55");
		Check(!FileSystem::exists(Cache), "An unapplied edit created a persistent draft");
		Workspace.DiscardPending();
		Check(!Workspace.HasPending(), "Discarding pending edits left changes behind");
		Workspace.Edit(Vehicle, Vehicle.DefinitionPath, {0, 0}, "55");
		Workspace.SaveToGame();
		Bytes Ledger = FileIO::Read(Cache);
		Workspace.Edit(Vehicle, Vehicle.DefinitionPath, {0, 0}, "75");
		Check(FileIO::Read(Cache) == Ledger, "Unapplied edits altered the rollback ledger");
		VehicleWorkspace Reopened;
		Reopened.Open(Catalogue, nullptr, Cache, Overrides);
		Check(Reopened.Document(Vehicle.DefinitionPath)
						  .Current.GetRoot()
						  .Child("speedLimits")
						  ->Text("forward") == "55" &&
				  !Reopened.HasPending(),
			  "A restart restored unapplied cached values");
		Workspace.DiscardPending();
		Check(Workspace.Document(Vehicle.DefinitionPath)
					  .Current.GetRoot()
					  .Child("speedLimits")
					  ->Text("forward") == "55",
			  "Closing discarded already applied values");
		// Older releases persisted pending drafts. Opening them must retain only
		// physical rollback records and must never reapply the pending values.
		YAML::Node Manifest = ReadManifest(Cache, "workspace.yaml");
		Manifest["schema"] = 2;
		std::vector<std::pair<std::string, Bytes>> LegacyFiles;
		Archive OldLedger(Cache);
		for (ZipEntry const& Entry : OldLedger.GetEntries())
		{
			if (Entry.Name != "workspace.yaml")
			{
				LegacyFiles.emplace_back(Entry.Name, OldLedger.Read(Entry));
			}

		}

		DataSection Draft = Workspace.Document(Vehicle.DefinitionPath).Current;
		Draft.GetRoot().Child("speedLimits")->Child("forward")->Set("75");
		LegacyFiles.emplace_back("draft/" + Vehicle.DefinitionPath, Draft.Serialize());
		std::string Text = YamlFile::Emit(Manifest);
		LegacyFiles.emplace_back("workspace.yaml", Bytes(Text.begin(), Text.end()));
		Archive::WriteZip(Cache, LegacyFiles);
		VehicleWorkspace Migrated;
		Migrated.Open(Catalogue, nullptr, Cache, Overrides);
		Check(!Migrated.HasPending() && Migrated.AppliedCount() == 1,
			  "A legacy draft was restored instead of discarded");
		Check(ReadManifest(Cache, "workspace.yaml")["schema"].as<int>() == 3,
			  "The legacy pending cache was not migrated");
		Archive NewLedger(Cache);
		Check(std::none_of(NewLedger.GetEntries().begin(), NewLedger.GetEntries().end(), IsDraftEntry),
			  "A legacy draft remained in the rollback ledger");
		Manifest["files"][0].remove("applied");
		Text = YamlFile::Emit(Manifest);
		LegacyFiles.back().second = Bytes(Text.begin(), Text.end());
		FileSystem::path PendingOnly = Output / "pending-lifetime/legacy-pending.ohcache";
		Archive::WriteZip(PendingOnly, LegacyFiles);
		VehicleWorkspace PendingLegacy;
		PendingLegacy.Open(Catalogue, nullptr, PendingOnly, Overrides);
		Check(!FileSystem::exists(PendingOnly) && !PendingLegacy.HasPending(),
			  "An unapplied legacy-only cache survived migration");
	}

	void WriteAtomicFixture(FileSystem::path const& Target)
	{
		FileIO::AtomicWrite(Target, Bytes{1, 2, 3});
	}

	void WriteSaveAsFixture(SaveGame& Account, FileSystem::path const& Root)
	{
		Account.Save(Root / "save-as.dat");
	}

	void TestRunningGameGuard()
	{
		FileSystem::path Root = Output / "write-guard";
		FileSystem::path Target = Root / "target.txt";
		std::string Original = "unchanged";
		FileIO::WriteText(Target, Original);
		wchar_t Self[32768]{};
		GetModuleFileNameW(nullptr, Self, DWORD(std::size(Self)));
		FileSystem::path FakeGame = Root / "WorldOfTanks.exe";
		Check(CopyFileW(Self, FileIO::NativePath(FakeGame).c_str(), false) != 0,
			  "Cannot prepare the process-detection fixture");
		std::wstring EventName = L"Local\\OffHangerWriteGuard-" + std::to_wstring(GetCurrentProcessId());
		HANDLE Event = CreateEventW(nullptr, true, false, EventName.c_str());
		std::wstring Command = L"\"" + FakeGame.wstring() + L"\" --hold-game-guard " + EventName;
		STARTUPINFOW Startup{sizeof(Startup)};
		PROCESS_INFORMATION Process{};
		Check(CreateProcessW(FileIO::NativePath(FakeGame).c_str(), Command.data(), nullptr, nullptr, false,
							 CREATE_NO_WINDOW, nullptr, nullptr, &Startup, &Process) != 0,
			  "Cannot start the process-detection fixture");

		try
		{
			Check(GameProcess::IsRunning(), "The running game process was not detected");
			Reject(std::bind_front(&FileIO::WriteText, std::ref(Target), "changed"),
				   "Direct writes were allowed while the game was running");
			Reject(std::bind_front(WriteAtomicFixture, std::cref(Target)),
				   "Atomic writes were allowed while the game was running");
			SaveGame Account;
			Account.SetRoot(Value::Make(ValueKind::Dictionary));
			Reject(std::bind_front(WriteSaveAsFixture, std::ref(Account), std::cref(Root)),
				   "Save-as was allowed while the game was running");
			Check(FileIO::Read(Target) == Bytes(Original.begin(), Original.end()),
				  "The game guard altered the original file");
		}
		catch (...)
		{
			SetEvent(Event);
			WaitForSingleObject(Process.hProcess, 10000);
			CloseHandle(Process.hThread);
			CloseHandle(Process.hProcess);
			CloseHandle(Event);
			throw;
		}

		SetEvent(Event);
		WaitForSingleObject(Process.hProcess, 10000);
		CloseHandle(Process.hThread);
		CloseHandle(Process.hProcess);
		CloseHandle(Event);
	}

	bool HasComponentFieldValue(std::string const& Path, std::string const& Value, VehicleValue const& Field)
	{
		return Field.DisplayPath == Path && Field.Value == Value;
	}

	void TestSharedComponentDependencies()
	{
		Catalog Catalogue = Fixture();

		for (Vehicle const& Vehicle : Catalogue.GetVehicles())
		{
			Add(Catalogue, Vehicle.DefinitionPath,
				"<root><hull><maxHealth>1200</maxHealth></hull>"
				"<engines><engineA>shared</engineA></engines>"
				"<turrets0><turret><guns><start>shared</start></guns></turret></turrets0></root>");
		}

		std::string Guns = std::string("scripts/item_defs/vehicles/ussr/components/guns.xml");
		Add(Catalogue, Guns,
			"<root><shared>"
			"<early><guns><late>shared</late></guns><shots><shellEarly>shared</shellEarly></shots></early>"
			"<start><reloadTime>11</reloadTime><guns><early>shared</early><late>shared</late></guns></start>"
			"<late><guns><deep>shared</deep></guns><shots><shellLate>shared</shellLate></shots></late>"
			"<deep><guns><start>shared</start></guns></deep>"
			"<unrelated><reloadTime>99</reloadTime></unrelated></shared>"
			"<start><reloadTime>22</reloadTime></start></root>");
		Add(Catalogue, "scripts/item_defs/vehicles/ussr/components/shells.xml",
			"<root><shared><shellEarly><damage>100</damage></shellEarly>"
			"<shellLate><damage>200</damage></shellLate>"
			"<unrelated><damage>999</damage></unrelated></shared></root>");

		for (std::pair<std::string const, Resource>& Pair : Catalogue.GetResources().GetFiles())
		{
			Resource& Resource = Pair.second;

			DataSection Document = DataSection::Parse(Resource.Read());
			Document.SetPacked(true);
			Resource.MemoryData = std::make_shared<Bytes const>(Document.Serialize());
		}

		VehicleWorkspace Workspace;
		Workspace.Open(Catalogue, nullptr, {}, Output / "component-dependencies");

		for (Vehicle const& Vehicle : Catalogue.GetVehicles())
		{
			const std::vector<DocumentScope>& Scopes = Workspace.VehicleScopes(Vehicle);
			Check(Scopes.size() == 10, "Transitive component dependencies are incomplete or duplicated");
			std::set<std::pair<std::string, NodeAddress>> Unique;
			std::set<NodeAddress> StartAddresses;

			for (DocumentScope const& Scope : Scopes)
			{
				Check(Unique.emplace(Scope.Path, Scope.Root).second, "A cyclic reference duplicated a scope");
				Check(Scope.Module != "unrelated", "An unreferenced shared component was included");
				if (Scope.Path == Guns && Scope.Module == "start")
				{
					StartAddresses.insert(Scope.Root);
				}

				if (Scope.Component == "guns" || Scope.Component == "shells")
				{
					Check(Workspace.SharedUsers(Scope).size() == 2,
						  "Transitive shared-component ownership is incomplete");
				}

			}

			Check(StartAddresses == std::set<NodeAddress>{{1}, {0, 1}},
				  "Same-named root and shared modules were incorrectly merged");
			std::vector<VehicleValue> Fields = Workspace.Values(Vehicle);

			for (const std::pair<std::string, std::string>& Pair :
				 std::vector<std::pair<std::string, std::string>>{{"/start/reloadTime", "22"},
																  {"/shared/start/reloadTime", "11"},
																  {"/shared/shellEarly/damage", "100"},
																  {"/shared/shellLate/damage", "200"}})
			{
				const std::string& Path = Pair.first;
				const std::string& Value = Pair.second;

				Check(std::any_of(Fields.begin(), Fields.end(),
								  std::bind_front(HasComponentFieldValue, std::cref(Path), std::cref(Value))),
					  "An indirectly referenced component field is missing");
			}

		}
	}

	static VehicleValue FindWorkspaceField(VehicleWorkspace& Workspace, Vehicle const& Vehicle,
										   std::string const& Suffix)
	{
		for (VehicleValue const& Field : Workspace.Values(Vehicle))
		{
			if (Field.DisplayPath.ends_with(Suffix))
			{
				return Field;
			}

		}

		throw std::runtime_error("Fixture field not found: " + Suffix);
	}

	void ImportForDifferentVehicle(VehicleWorkspace& Imported, Catalog const& Catalogue)
	{
		Imported.ImportChanges(Output / "one.ohvehicles", &Catalogue.GetVehicles()[1]);
	}

	void ImportForSelectedVehicle(VehicleWorkspace& Imported, Vehicle const& Vehicle)
	{
		Imported.ImportChanges(Output / "one.ohvehicles", &Vehicle);
	}

	bool IsEngineParameter(ParameterInfo const& Item)
	{
		return Item.Category == "engine";
	}

	bool IsUnrelatedField(VehicleValue const& Field)
	{
		return Field.DisplayPath.find("unrelated") != std::string::npos;
	}

	void OpenWorkspaceWithDifferentOverrides(Catalog const& Catalogue, FileSystem::path const& Root,
											 FileSystem::path const& OtherRoot)
	{
		VehicleWorkspace WrongDirectory;
		WrongDirectory.Open(Catalogue, nullptr, Root / "Cache/workspace.ohcache",
							OtherRoot / "game-overrides");
	}

	void TestWorkspace()
	{
		Catalog Catalogue = Fixture();
		Vehicle const& Vehicle = Catalogue.GetVehicles()[0];
		FileSystem::path Root = Output / "machine-one", OtherRoot = Output / "machine-two";
		FileSystem::path Target = Root / "game-overrides" / TextUtils::Wide(Vehicle.DefinitionPath);
		Bytes SourceBytes = Catalogue.GetResources().Find(Vehicle.DefinitionPath)->Read();
		std::string Before = std::string("<!--offline patch stays intact-->\n") +
							 std::string(SourceBytes.begin(), SourceBytes.end());
		FileIO::WriteText(Target, Before);
		Add(Catalogue, Vehicle.DefinitionPath, Before);
		VehicleWorkspace Workspace;
		Workspace.Open(Catalogue, nullptr, Root / "Cache/workspace.ohcache", Root / "game-overrides");
		std::vector<VehicleValue> Fields = Workspace.Values(Vehicle);

		VehicleValue Speed = FindWorkspaceField(Workspace, Vehicle, "/speedLimits/forward"),
					 Power = FindWorkspaceField(Workspace, Vehicle, "/engineA/power");
		Check(Power.SharedVehicles.size() == 2, "Shared module users were not resolved");
		Check(std::none_of(Fields.begin(), Fields.end(), IsUnrelatedField),
			  "Unrelated shared module is visible");
		Workspace.Edit(Vehicle, Speed.Document, Speed.Address, "55");
		Workspace.Edit(Vehicle, Power.Document, Power.Address, "750");
		Check(!FileSystem::exists(Root / "Cache/workspace.ohcache"), "Pending edits were persisted to disk");
		Reject(std::bind_front(&VehicleWorkspace::Edit, std::ref(Workspace), std::ref(Vehicle),
							   std::ref(Power.Document), std::ref(Power.Address), "nan"),
			   "Invalid numeric value accepted");
		Reject(std::bind_front(&VehicleWorkspace::Edit, std::ref(Workspace), std::ref(Vehicle),
							   std::ref(Vehicle.ListPath), NodeAddress{1, 1}, "11"),
			   "Another vehicle's metadata was editable");
		Workspace.ExportChanges(Output / "all.ohvehicles");
		Workspace.ExportChanges(Output / "one.ohvehicles", &Vehicle);
		VehicleWorkspace Imported;
		Imported.Open(Catalogue, nullptr, OtherRoot / "Cache/workspace.ohcache",
					  OtherRoot / "game-overrides");
		Check(Imported.ImportChanges(Output / "one.ohvehicles", &Vehicle) == 2,
			  "Cross-machine import changed field count");
		Check(Imported.Get(Speed.Document).Current.GetRoot().Child("speedLimits")->Text("forward") == "55",
			  "Imported speed differs");
		Reject(std::bind_front(ImportForDifferentVehicle, std::ref(Imported), std::cref(Catalogue)),
			   "Wrong-vehicle import accepted");
		Imported.Edit(Vehicle, Speed.Document, Speed.Address, "99");
		Reject(std::bind_front(ImportForSelectedVehicle, std::ref(Imported), std::cref(Vehicle)),
			   "Conflicting target value accepted");
		Check(
			Imported.Get(Power.Document).Current.GetRoot().Child("shared")->Child("engineA")->Text("power") ==
				"750",
			"Rejected import partly altered shared data");
		Workspace.SaveToGame();
		Check(!Workspace.HasPending() && Workspace.AppliedCount() == 2,
			  "Applied changes disappeared from tracking");
		Workspace.ExportChanges(Output / "after-apply.ohvehicles", &Vehicle);
		VehicleWorkspace Restarted;
		Restarted.Open(Catalogue, nullptr, Root / "Cache/workspace.ohcache", Root / "game-overrides");
		Check(!Restarted.HasPending() && Restarted.AppliedCount() == 2,
			  "Applied ledger did not survive restart");
		Bytes Saved = FileIO::Read(Target);
		FileIO::WriteText(Target, "external change");
		Reject(
			std::bind_front(&VehicleWorkspace::ResetAll, std::ref(Restarted), VehicleWorkspace::Progress{}),
			"Reset overwrote an external change");
		FileIO::Write(Target, Saved);
		Restarted.ResetAll();
		Check(FileIO::Read(Target) == Bytes(Before.begin(), Before.end()),
			  "Global reset did not restore exact patch bytes");
		Check(!FileSystem::exists(Root / "game-overrides" / TextUtils::Wide(Power.Document)),
			  "Global reset did not remove an editor-created override");
		Restarted.SetPriceCurrency(Vehicle, false);
		Check(!Restarted.PriceCurrency(Vehicle), "Controlled price currency edit failed");
		Restarted.ExportChanges(Output / "currency.ohvehicles", &Vehicle);
		ParameterDefinitions Definitions(FileSystem::path(OHEDITOR_SOURCE_DIRECTORY) /
										 "assets/Config/parameters.yaml");
		VehicleCategory Class = Definitions.Classify(
			Vehicle, Restarted.Document(Vehicle.ListPath).Current.GetRoot().Child(Vehicle.Model));
		Check(Class.Kind == "reward", "Premium reward classification is incorrect");
		std::vector<ParameterInfo> Parameters = Definitions.Build(Restarted, Vehicle, true);
		Check(std::any_of(Parameters.begin(), Parameters.end(), IsEngineParameter),
			  "Engine form fields missing");
		Workspace.Edit(Vehicle, Speed.Document, Speed.Address, "77");
		Reject(
			std::bind_front(&VehicleWorkspace::SaveToGame, std::ref(Workspace), VehicleWorkspace::Progress{}),
			"An older editor instance overwrote a newer cache");
		FileSystem::path LockPath = Root / "Cache/workspace.ohcache.lock";
		HANDLE Lock = CreateFileW(LockPath.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
								  FILE_ATTRIBUTE_NORMAL, nullptr);
		Check(Lock != INVALID_HANDLE_VALUE, "Cannot acquire the fixture cache lock");
		Reject(
			std::bind_front(&VehicleWorkspace::SaveToGame, std::ref(Restarted), VehicleWorkspace::Progress{}),
			"Two writers entered the same cache transaction");
		CloseHandle(Lock);
		Restarted.SaveToGame();

		Reject(std::bind_front(OpenWorkspaceWithDifferentOverrides, std::cref(Catalogue), std::cref(Root),
							   std::cref(OtherRoot)),
			   "A local cache was restored into another game directory");
	}

	void BuildBenchmarkParameters(Catalog const& Catalogue, VehicleWorkspace& Workspace,
								  ParameterDefinitions const& Rules)
	{
		for (char const* Name : {"china:Ch19_121", "china:Ch23_112", "china:Ch11_110", "china:Ch19_121"})
		{
			Vehicle const* Vehicle = Catalogue.ByName(Name);
			Check(Vehicle != nullptr, "A benchmark vehicle is missing");
			std::vector<ParameterInfo> Parameters = Rules.Build(Workspace, *Vehicle, true);
			Check(!Parameters.empty(), "A benchmark vehicle has no parameters");
		}
	}

	void CollectBenchmarkCandidates(std::vector<RecruitCandidate>& Candidates, CrewCatalog const& CrewNames)
	{
		Candidates = Barracks::Candidates(CrewNames);
	}

	void LoadBenchmarkDefinitions(std::unique_ptr<ParameterDefinitions>& Rules)
	{
		Rules = std::make_unique<ParameterDefinitions>(FileSystem::path(OHEDITOR_SOURCE_DIRECTORY) /
													   "assets/Config/parameters.yaml");
	}

	template <class Operation>
	static void MeasureBenchmark(YAML::Node& Report, std::string const& Name, Operation const& Action)
	{
		std::chrono::steady_clock::time_point Started = std::chrono::steady_clock::now();
		Action();
		double Milliseconds =
			std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - Started).count();
		Report[Name] = Milliseconds;
		std::cout << Name << ": " << Milliseconds << " ms\n" << std::flush;
	}

	void OpenBenchmarkWorkspace(VehicleWorkspace& Workspace, Catalog const& Catalogue)
	{
		Workspace.Open(Catalogue, nullptr, {}, Output / "benchmark-overrides");
	}

	void RefreshBenchmarkListings(VehicleListIndex& Listings, Catalog const& Catalogue,
								  VehicleWorkspace& Workspace, ParameterDefinitions const& Rules,
								  YAML::Node& Report)
	{
		Listings.Refresh(Catalogue, Workspace, Rules);
		std::vector<size_t> Rows = Listings.Select({});
		Report["visible_vehicles"] = Rows.size();
	}

	void BenchmarkPerformance(FileSystem::path const& Game)
	{
		YAML::Node Report;

		Catalog Catalogue;
		MeasureBenchmark(Report, "resources",
						 std::bind_front(&ResourceIndex::Scan, std::ref(Catalogue.GetResources()),
										 std::cref(Game), std::function<void(std::string const&)>{}));
		MeasureBenchmark(Report, "catalogue",
						 std::bind_front(&Catalog::Rebuild, std::ref(Catalogue),
										 std::function<void(std::string const&)>{}));
		std::unique_ptr<ParameterDefinitions> Rules;

		MeasureBenchmark(Report, "definitions", std::bind_front(LoadBenchmarkDefinitions, std::ref(Rules)));

		VehicleWorkspace Workspace;
		MeasureBenchmark(Report, "workspace",
						 std::bind_front(OpenBenchmarkWorkspace, std::ref(Workspace), std::cref(Catalogue)));
		CrewCatalog CrewNames;
		MeasureBenchmark(Report, "crew_catalogue",
						 std::bind_front(&CrewCatalog::Scan, std::ref(CrewNames), std::cref(Catalogue)));
		std::vector<RecruitCandidate> Candidates;
		MeasureBenchmark(
			Report, "recruit_candidates",
			std::bind_front(CollectBenchmarkCandidates, std::ref(Candidates), std::cref(CrewNames)));
		Report["recruitable_crew"] = Candidates.size();
		VehicleListIndex Listings;

		for (int Pass = 0; Pass < 3; ++Pass)
		{
			MeasureBenchmark(Report, "list_" + std::to_string(Pass),
							 std::bind_front(RefreshBenchmarkListings, std::ref(Listings),
											 std::cref(Catalogue), std::ref(Workspace), std::cref(*Rules),
											 std::ref(Report)));
		}

		for (int Pass = 0; Pass < 3; ++Pass)
		{
			MeasureBenchmark(Report, "switch_data_" + std::to_string(Pass),
							 std::bind_front(BuildBenchmarkParameters, std::cref(Catalogue),
											 std::ref(Workspace), std::cref(*Rules)));
		}

		Report["vehicles"] = Catalogue.GetVehicles().size();
		if (!GameProcess::IsRunning())
		{
			YamlFile::Write(Output / "performance.yaml", Report);
		}

		std::cout << "Benchmark output: " << FileIO::PathUtf8(Output) << '\n';
	}

	bool AllowsFixtureRole(RecruitCandidate const& Candidate, int Nation, int R)
	{
		return Candidate.Allows(Nation, R);
	}

	bool IsModePowerField(ParameterInfo const& Info)
	{
		return Info.Field.DisplayPath.ends_with("/mechanics/powerMode/vehicleParams/enginePower");
	}

	bool IsOriginalPitchAngle(ParameterInfo const& Info)
	{
		return Info.Transform == ParameterTransform::PitchAngles && !Info.InvertAngleSign &&
			   ParameterDefinitions::DisplayValue(Info, Info.Field.Value) == "-3";
	}

	bool IsStunField(ParameterInfo const& Info)
	{
		return TextUtils::Lower(Info.Field.DisplayPath).find("stun") != std::string::npos;
	}

	bool PresentedFieldEndsWith(std::string const& Ending, ParameterInfo const& Info)
	{
		return Info.Field.DisplayPath.ends_with(Ending);
	}

	static bool HasPresentedField(std::vector<ParameterInfo> const& Values, std::string const& Ending)
	{
		return std::any_of(Values.begin(), Values.end(),
						   std::bind_front(PresentedFieldEndsWith, std::cref(Ending)));
	}

	bool VehicleNameContains(char const* Needle, Vehicle const& Vehicle)
	{
		return Vehicle.Name.find(Needle) != std::string::npos;
	}

	void TestInstallation(FileSystem::path const& Game, FileSystem::path const& SavePath)
	{
		Catalog Catalogue;
		Catalogue.Scan(Game);
		Check(Catalogue.GetVehicles().size() > 1000, "Installed catalogue is unexpectedly small");
		FileSystem::path Bundled =
			FileSystem::path(OHEDITOR_SOURCE_DIRECTORY) / "assets/Defaults/scripts.pkg";
		DefaultResources Defaults(FileSystem::is_regular_file(Bundled) ? Bundled
																	   : Game / L"res/packages/scripts.pkg");
		ParameterDefinitions Definitions(FileSystem::path(OHEDITOR_SOURCE_DIRECTORY) /
										 "assets/Config/parameters.yaml");
		VehicleWorkspace Workspace;
		Workspace.Open(Catalogue, &Defaults, {}, Output / "integration-overrides");
		CrewCatalog NativeCrew;
		NativeCrew.Scan(Catalogue);

		for (char const* Name : {"ussr:Observer", "china:Ch00_ClingeBot_SH"})
		{
			Vehicle const* System = Catalogue.ByName(Name);
			Check(System && Definitions.Classify(*System, nullptr, &Catalogue).HiddenByDefault,
				  "Native observer or mode bot was offered as a normal recruitment vehicle");
		}

		Check(NativeCrew.GetBrotherhoodSkill() != 0, "Installed Brothers in Arms definition is missing");
		std::vector<RecruitCandidate> Recruits = Barracks::Candidates(NativeCrew);
		Check(Recruits.size() > 200 && Recruits.size() < NativeCrew.GetGroups().size(),
			  "Native recruit entries were not consolidated across nations");
		std::set<std::string> RecruitKeys;

		for (RecruitCandidate const& Candidate : Recruits)
		{
			Check(!Candidate.Theme.empty() && !Candidate.ThemeLabel.empty() &&
					  Candidate.Name.find("?empty?") == std::string::npos,
				  "A native recruit has an empty theme or a placeholder name");
			Check(RecruitKeys.insert(Candidate.Key).second, "Duplicate native recruit candidate");
			for (RecruitVariant const& Variant : Candidate.Variants)
			{
				Check(Variant.Nation >= 0 && Variant.Nation < 11 && !Variant.Roles.empty(),
					  "Unresolved native recruit restrictions");
			}

		}

		for (char const* Prefix :
			 {"girls_und_panzer_", "men_Offspring_", "ny26_", "tankmen_bp19_", "hw25_", "men_race19_"})
		{
			std::set<std::string> Themes;
			size_t Members = 0;

			for (CrewGroup const& Group : NativeCrew.GetGroups())
			{
				if (Group.Key.starts_with(Prefix))
				{
					Themes.insert(Group.Theme);
					++Members;
				}

			}

			Check(Members > 1 && Themes.size() == 1,
				  "A native multi-member event was split across different themes");
		}

		SaveGame RecruitmentCopy;
		RecruitmentCopy.SetRoot(Value::Make(ValueKind::Dictionary));
		RecruitmentCopy.GetRoot()->Set("vehicles", Value::Make(ValueKind::Dictionary));
		size_t NativeRecruited = 0;

		for (RecruitCandidate const& Candidate : Recruits)
		{
			if (NativeRecruited >= 5)
			{
				break;
			}

			for (Vehicle const& Vehicle : Catalogue.GetVehicles())
			{
				if (Vehicle.Listed && Vehicle.Enabled && !Vehicle.Conflict && Vehicle.TypeCd &&
					Vehicle::ClassFromTags(Vehicle.Tags) && Candidate.AllowsVehicle(Vehicle))
				{
					std::vector<int> Roles = Barracks::VehicleRoles(Catalogue, Vehicle);
					decltype(Roles)::iterator Role = std::find_if(
						Roles.begin(), Roles.end(),
						std::bind_front(AllowsFixtureRole, std::cref(Candidate), Vehicle.NationId));
					if (Role == Roles.end())
					{
						continue;
					}

					Barracks::Recruit(RecruitmentCopy, Catalogue, NativeCrew, Candidate, Vehicle.NationId,
									  Vehicle::ClassFromTags(Vehicle.Tags), Vehicle.TypeCd, *Role);
					++NativeRecruited;
					break;
				}

			}

		}

		Check(NativeRecruited == 5, "Native recruitment could not resolve complete permitted specifications");

		for (OwnedCrew const& Crew : Barracks::Roster(RecruitmentCopy, Catalogue, NativeCrew))
		{
			Check(Crew.Valid && !Crew.VehicleId && Crew.Info.FreeSkills == 1 &&
					  Crew.Info.LastSkillLevel == 100 &&
					  Crew.Info.Skills == std::vector<uint8_t>{NativeCrew.GetBrotherhoodSkill()},
				  "Native recruited crew lacks gifted 100% Brothers in Arms");
		}

		size_t Modes{};

		for (Vehicle const& Vehicle : Catalogue.GetVehicles())
		{
			if (::Vehicle const* Base = Catalogue.ModeBase(Vehicle))
			{
				Section* Metadata =
					Base->ListPath.empty()
						? nullptr
						: Workspace.Document(Base->ListPath).Current.GetRoot().Child(Base->Model);
				VehicleCategory ParentCategory = Definitions.Classify(*Base, Metadata, &Catalogue);
				VehicleCategory ModeCategory = Definitions.Classify(Vehicle, Metadata, &Catalogue);
				Check(Vehicle.DisplayName == Base->DisplayName + " Siege Mode" &&
						  ModeCategory.Kind == ParentCategory.Kind &&
						  ModeCategory.HiddenByDefault == ParentCategory.HiddenByDefault,
					  "An installed mode has the wrong caption or acquisition category");
				++Modes;
			}

		}

		Check(Modes > 40, "Installed mode-definition coverage is unexpectedly small");

		for (int Order : {0, 1, 2})
		{
			std::vector<size_t> Rows = Catalogue.Search("");
			Catalogue.SortForDisplay(Rows, Order);

			for (size_t Index = 0; Index < Rows.size(); ++Index)
			{
				if (::Vehicle const* Base = Catalogue.ModeBase(Catalogue.GetVehicles()[Rows[Index]]))
				{
					Check(Index && &Catalogue.GetVehicles()[Rows[Index - 1]] == Base,
						  "Sorting detached an installed mode from its base vehicle");
				}

			}

		}

		std::string NumericReport = "vehicle\tfield\tnative\tedited\n";
		std::set<std::string> VerifiedNumbers;

		for (char const* Name : {"china:Ch03_WZ-111", "sweden:S11_Strv_103B", "usa:A01_T1_Cunningham"})
		{
			Vehicle const* Sample = Catalogue.ByName(Name);
			Check(Sample != nullptr, "An installed numeric-regression vehicle is missing");

			for (VehicleValue const& Field : Workspace.Values(*Sample))
			{
				for (char const* Suffix :
					 {"/reloadTime", "/aimingTime", "/rotationSpeed", "/speedLimits/forward",
					  "/speedLimits/backward", "/smplEnginePower", "/smplFwMaxSpeed", "/repairTime"})
				{
					if (!Field.DisplayPath.ends_with(Suffix) || VerifiedNumbers.contains(Suffix) ||
						Field.ReadOnly ||
						VehicleWorkspace::Resolve(Workspace.Document(Field.Document).Current, Field.Address)
								.ValueType != 2)
					{
						continue;
					}

					double Changed = std::stod(Field.Value) + 0.125;
					std::string Value = std::to_string(Changed);
					Workspace.Edit(*Sample, Field.Document, Field.Address, Value);
					DataSection Roundtrip =
						DataSection::Parse(Workspace.Document(Field.Document).Current.Serialize());
					Check(std::stod(VehicleWorkspace::Resolve(Roundtrip, Field.Address).Value) == Changed,
						  "A native whole-number parameter truncated a decimal edit");
					NumericReport +=
						Sample->Name + "\t" + Field.DisplayPath + "\t" + Field.Value + "\t" + Value + "\n";
					VerifiedNumbers.insert(Suffix);
				}

			}

		}

		Check(VerifiedNumbers.contains("/reloadTime") && VerifiedNumbers.size() >= 5,
			  "Native integer-to-decimal parameter coverage is incomplete");
		FileIO::WriteText(Output / "numeric-input-audit.tsv", NumericReport);
		Workspace.DiscardPending();
		YAML::Node Audit;

		for (Vehicle const& Vehicle : Catalogue.GetVehicles())
		{
			Section const* Metadata =
				Vehicle.ListPath.empty()
					? nullptr
					: Workspace.Document(Vehicle.ListPath).Current.GetRoot().Child(Vehicle.Model);
			VehicleCategory Category = Definitions.Classify(Vehicle, Metadata, &Catalogue);
			YAML::Node Record = Audit[Vehicle.Name];
			Record["display"] = Vehicle.DisplayName;
			Record["availability"] = Category.Availability;
			Record["hidden"] = Category.HiddenByDefault;
			Record["kind"] = Category.Kind;
			if (!Category.Source.empty())
			{
				Record["source"] = Category.Source;
			}

		}

		YamlFile::Write(Output / "vehicle-availability-audit.yaml", Audit);
		std::string MechanicReport = "vehicle\tcategory\tfield\tlabel\n";

		for (Vehicle const& Vehicle : Catalogue.GetVehicles())
		{
			if (Vehicle.Tier >= 11 && !Vehicle.DefinitionPath.empty() &&
				Workspace.Document(Vehicle.DefinitionPath).Current.GetRoot().Child("mechanics"))
			{
				for (ParameterInfo const& Info : Definitions.Build(Workspace, Vehicle, true))
				{
					if (Info.Field.DisplayPath.starts_with("/mechanics/"))
					{
						MechanicReport += Vehicle.Name + "\t" + Info.Category + "\t" +
										  Info.Field.DisplayPath + "\t" + Info.Label + "\n";
					}

				}

			}

		}

		FileIO::WriteText(Output / "mechanic-coverage.tsv", MechanicReport);
		Check(!Audit["usa:A176_M103_110_CFE_R"]["hidden"].as<bool>(), "Rambo was hidden as a rental copy");
		Check(!Audit["czech:Cz21_Vz_60S"]["hidden"].as<bool>(), "The Vz. 60S base vehicle was hidden");
		Check(Audit["uk:GB12_Conqueror_FL"]["availability"].as<std::string>() == "rental",
			  "Conqueror FL was not classified as a rental");
		Check(Audit["sweden:S10_Strv_103_0_Series_FL_siege_mode"]["hidden"].as<bool>() &&
				  Audit["sweden:S10_Strv_103_0_Series_FL_siege_mode"]["kind"].as<std::string>() ==
					  "unavailable",
			  "The Strv 1030 FL mode escaped the unavailable-vehicle filter");
		VehicleFactory Factory(Catalogue);
		Vehicle const* Merkava = Catalogue.ByName("ussr:R1010_Merkava_LP_T");
		Check(Merkava && Merkava->Extension && Merkava->Listed && Merkava->Enabled && !Merkava->Conflict,
			  "The installed Merkava LP T extension is not registered and enabled");
		Check(!Audit[Merkava->Name]["hidden"].as<bool>() &&
				  Audit[Merkava->Name]["kind"].as<std::string>() == "reward",
			  "The playable Merkava LP T extension was classified as unavailable");
		VehicleListIndex ExtensionListings;
		ExtensionListings.Refresh(Catalogue, Workspace, Definitions);
		size_t MerkavaIndex = size_t(Merkava - Catalogue.GetVehicles().data());
		Check(ExtensionListings.Matches(MerkavaIndex, {}) &&
				  !ExtensionListings.Matches(MerkavaIndex, {"", "unavailable"}),
			  "Shared parameter, garage and add filters hide the Merkava LP T extension");
		SaveSession ExtensionSave;
		ExtensionSave.GetAccount().SetRoot(Value::Make(ValueKind::Dictionary));
		ValuePtr ExtensionGarage = Value::Make(ValueKind::Dictionary);
		ExtensionGarage->Set(1, Factory.Stock(*Merkava).Record());
		ExtensionSave.GetAccount().GetRoot()->Set("vehicles", ExtensionGarage);
		Check(ExtensionSave.PreviewCleanup(Catalogue, CleanupKind::Unavailable, Definitions).empty() &&
				  ExtensionSave.PreviewCleanup(Catalogue, CleanupKind::Invalid, Definitions).empty(),
			  "Vehicle cleanup offered to delete a playable Merkava LP T extension");
		size_t StockCount{}, FailureCount{};
		std::string Failures, ParameterReport = "vehicle\tcategory\tmodule\tfield\tlabel\n";

		for (Vehicle const& Vehicle : Catalogue.GetVehicles())
		{
			if (!Vehicle.Enabled || !Vehicle.Listed || Vehicle.Conflict || Vehicle.DefinitionPath.empty())
			{
				continue;
			}

			try
			{
				StockVehicle Stock = Factory.Stock(Vehicle);
				Check(Vehicle::DecodeTypeCd(Stock.Descriptor) == Vehicle.TypeCd,
					  "Stock descriptor identity changed");
				Check(Stock.Record()->Get("eqs")->Items.size() == Stock.EquipmentSlots,
					  "Equipment slot count mismatch");
				++StockCount;
			}
			catch (std::exception const& Error)
			{
				++FailureCount;
				Failures += Vehicle.Name + "\t" + Error.what() + "\n";
			}
		}

		FileIO::WriteText(Output / "stock-failures.tsv", Failures);
		Check(StockCount > 1000 && FailureCount == 0, "Installed vehicle stock data did not validate");
		Vehicle const* Type59 = Catalogue.ByName("china:Ch01_Type59");
		Check(Type59 != nullptr, "Type 59 is missing");
		std::vector<ParameterInfo> Fields = Definitions.Build(Workspace, *Type59, true);
		size_t NormalPower{}, PhysicsPower{}, Terrain{};
		std::set<std::string> Categories;

		for (ParameterInfo const& Info : Fields)
		{
			Categories.insert(Info.Category);
			NormalPower += Info.Field.DisplayPath.ends_with("/power");
			PhysicsPower += Info.Field.DisplayPath.ends_with("/smplEnginePower");
			Terrain += Info.Field.DisplayPath.ends_with("/terrainResistance");
			ParameterReport += Type59->Name + "\t" + Info.Category + "\t" + Info.Field.Module + "\t" +
							   Info.Field.DisplayPath + "\t" + Info.Label + "\n";
			Check(!Info.Help.empty(), "A parameter has no help text");
		}

		for (char const* Needle : {"R170_IS_2_II", "F10_AMX_50B", "Progetto_M35", "A38_T92",
								   "GB152_AT_FV230_Breaker", "Ch19_121", "G185_Leopard_120_Verbessert"})
		{
			std::vector<Vehicle>::iterator Sample =
				std::find_if(Catalogue.GetVehicles().begin(), Catalogue.GetVehicles().end(),
							 std::bind_front(VehicleNameContains, Needle));
			Check(Sample != Catalogue.GetVehicles().end(),
				  "A representative native mechanism vehicle is missing");
			std::vector<ParameterInfo> SampleFields = Definitions.Build(Workspace, *Sample, true);
			for (ParameterInfo const& Info : SampleFields)
			{
				ParameterReport += Sample->Name + "\t" + Info.Category + "\t" + Info.Field.Module + "\t" +
								   Info.Field.DisplayPath + "\t" + Info.Label + "\n";
			}

			for (DocumentScope const& Scope : Workspace.VehicleScopes(*Sample))
			{
				if (Scope.Component == "vehicle" || Scope.Component == "guns" || Scope.Component == "shells")
				{
					DataSection const& Data = Workspace.Document(Scope.Path).Current;
					FileIO::WriteText(Output / "definitions" / TextUtils::Wide(Scope.Path), Data.Xml());
				}

			}

			if (std::string(Needle) == "R170_IS_2_II")
			{
				Check(HasPresentedField(SampleFields, "/dualGun/chargeTime") &&
						  HasPresentedField(SampleFields, "/dualGun/reloadTimes"),
					  "Native double-gun form values are missing");
			}

			if (std::string(Needle) == "F10_AMX_50B")
			{
				Check(HasPresentedField(SampleFields, "/clip/count") &&
						  HasPresentedField(SampleFields, "/clip/rate"),
					  "Native magazine form values are missing");
			}

			if (std::string(Needle) == "A38_T92")
			{
				Check(std::any_of(SampleFields.begin(), SampleFields.end(), IsStunField),
					  "Artillery stun form values are missing");
			}

			if (std::string(Needle) == "GB152_AT_FV230_Breaker")
			{
				decltype(SampleFields)::iterator PowerMode =
					std::find_if(SampleFields.begin(), SampleFields.end(), IsModePowerField);

				Check(PowerMode != SampleFields.end() && PowerMode->Category == "engine",
					  "Breaker power mode is missing or classified as a gun mechanic");
			}

			if (std::string(Needle) == "Ch19_121")
			{
				// An installed vehicle may already contain applied edits. Exercise its largest
				// depression group without assuming the original five-degree value is still present.
				ParameterInfo const* Depression{};

				for (ParameterInfo const& Info : SampleFields)
				{
					if (Info.Transform == ParameterTransform::PitchAngles && !Info.InvertAngleSign &&
						Info.Field.Document == Sample->DefinitionPath &&
						Info.Field.DisplayPath.ends_with("/pitchLimits/maxPitch") &&
						!Info.Components.empty() &&
						(!Depression || Info.Components.size() > Depression->Components.size()))
					{
						Depression = &Info;
					}

				}

				Check(Depression != nullptr, "121 depression profile was not recognized");
				double OriginalAngle =
					std::stod(ParameterDefinitions::DisplayValue(*Depression, Depression->Field.Value));
				double ChangedAngle = OriginalAngle < 85 ? OriginalAngle + 2 : OriginalAngle - 2;
				std::string Stored = ParameterDefinitions::StoredValue(
					*Depression, std::to_string(ChangedAngle), Depression->Field.Value);
				std::istringstream Before(Depression->Field.Value), After(Stored);
				std::vector<double> OldValues, NewValues;
				double Number;
				while (Before >> Number)
				{
					OldValues.push_back(Number);
				}
				while (After >> Number)
				{
					NewValues.push_back(Number);
				}
				Check(OldValues.size() == NewValues.size(), "121 pitch profile changed its shape");

				for (size_t Index = 0; Index < OldValues.size(); ++Index)
				{
					Check(NewValues[Index] == (Index % 2 == 1 && OldValues[Index] == OriginalAngle
												   ? ChangedAngle
												   : OldValues[Index]),
						  "121 depression editing changed coordinates or restricted-angle regions");
				}

			}

			if (std::string(Needle) == "G185_Leopard_120_Verbessert")
			{
				Check(std::any_of(SampleFields.begin(), SampleFields.end(), IsOriginalPitchAngle),
					  "Leopard 120 rear depression restriction lost its negative sign");
			}

		}

		FileIO::WriteText(Output / "parameter-coverage.tsv", ParameterReport);
		Check(NormalPower && PhysicsPower && Terrain,
			  "Main/physics engine or terrain copies are missing from forms");
		Check(Categories.contains("gun") && Categories.contains("shell") && Categories.contains("turret"),
			  "A requested parameter category is empty");
		DataSection Initial = Workspace.Document(Type59->DefinitionPath).Current;
		Workspace.ResetVehicle(*Type59);
		Check(Workspace.Get(Type59->DefinitionPath).Current.GetRoot().Child("hull") != nullptr,
			  "Reset destroyed the hull definition");
		Check(Workspace.Get(Type59->DefinitionPath).Current.IsPacked() == Initial.IsPacked(),
			  "Reset changed installed XML storage type");
		AssemblySelection Collision;
		Collision.Collision = true;
		Mesh Mesh =
			VehicleModel::Build(Catalogue, *Type59, Workspace.Get(Type59->DefinitionPath).Current, Collision);
		Check(Mesh.Triangles.size() > 100, "Reset vehicle collision geometry could not be read");
		std::cout << "Catalogue " << Catalogue.GetVehicles().size() << "; stock " << StockCount
				  << "; form fields " << Fields.size() << "; collision triangles " << Mesh.Triangles.size()
				  << '\n';

		if (!SavePath.empty())
		{
			SaveGame Account;
			Account.Open(SavePath);
			Bytes Original = Pickle::Write(Account.GetRoot());
			Check(Pickle::Equal(Account.GetRoot(), Pickle::Read(Original)),
				  "Live-save read-only roundtrip mismatch");
			size_t Known{};
			for (OwnedVehicle const& Vehicle : Account.Inventory(Catalogue))
			{
				Known += Vehicle.Known;
			}

			Check(Known == Account.GetRoot()->Get("vehicles")->Pairs.size(),
				  "Unresolved save vehicle identity");
			FileIO::Write(Output / "account-roundtrip.dat", Original);
			SaveGame Copy;
			Copy.Open(Output / "account-roundtrip.dat");
			unsigned long long OriginalCount = Copy.Inventory(Catalogue).size();
			int64_t Credits = Copy.Currency("credits");
			Copy.SetCurrency("credits", Credits + 123);
			int64_t SourceWithCrew = Copy.AddVehicle(*Type59, Catalogue, true);
			++OriginalCount;
			Check(!CrewAssignments::Slots(Copy, {SourceWithCrew}).empty(),
				  "Adding a vehicle did not create its crew");
			int64_t Clone = Copy.CloneVehicle(SourceWithCrew, true);
			Check(Copy.Inventory(Catalogue).size() == OriginalCount + 1, "Cloned vehicle is missing");
			std::vector<CrewSlot> Crew = CrewAssignments::Slots(Copy, {Clone});
			Check(!Crew.empty(), "Cloned crew is missing");
			std::set<int64_t> CloneCrewIds;
			for (CrewSlot const& Slot : Crew)
			{
				Check(CloneCrewIds.insert(Slot.InventoryId).second, "Cloned crew IDs are not unique");
			}

			Copy.SetVehicleXp(Type59->TypeCd, 12345);
			FileSystem::path SavedCopy = Output / "edited-account.dat";
			Copy.Save(SavedCopy);
			SaveGame Reloaded;
			Reloaded.Open(SavedCopy);
			Check(Reloaded.Currency("credits") == Credits + 123 &&
					  Reloaded.VehicleXp(Type59->TypeCd) == 12345,
				  "Account resource/vehicle XP edits did not survive saving");
			Reloaded.RemoveVehicle(Clone);
			Check(Reloaded.Inventory(Catalogue).size() == OriginalCount,
				  "Removing the cloned vehicle failed");
			std::cout << "Read-only account identities: " << Known << '\n';
		}
	}
} // namespace

static bool HasFixtureLabel(char const* Name, ValuePtr const& Entry)
{
	return Entry->Items[0]->Text == Name && !Entry->Items[1]->Items[0]->Text.empty();
}

int wmain(int ArgumentCount, wchar_t** Arguments)
{
	if (ArgumentCount == 3 && std::wstring_view(Arguments[1]) == L"--hold-game-guard")
	{
		HANDLE Event = OpenEventW(SYNCHRONIZE, false, Arguments[2]);

		if (Event)
		{
			WaitForSingleObject(Event, 10000);
			CloseHandle(Event);
		}

		return 0;
	}

	try
	{
		Output = FileSystem::path(OHEDITOR_SOURCE_DIRECTORY) / "build/verification" /
				 TextUtils::Wide(TextUtils::Timestamp());
		FileSystem::create_directories(Output);

		if (ArgumentCount == 4 && std::wstring_view(Arguments[1]) == L"--prepare-ui-invalid-copy")
		{
			SaveGame Copy;
			Copy.Open(Arguments[2]);
			std::string SourceHash = FileIO::Sha256File(Arguments[2]);
			Check(!Copy.IsLegacyJson(), "UI invalid-record fixture requires a modern save copy");
			ValuePtr Vehicles = Copy.GetRoot()->Get("vehicles");
			int64_t Id = 900000;
			while (Vehicles->Get(Id))
			{
				++Id;
			}
			ValuePtr Invalid = Value::Make(ValueKind::Dictionary);
			Invalid->Set("compDescr", Value::FromBytes(Bytes{0xf3, 0xff, 0xff}));
			Invalid->Set("crew", Value::MakeList());
			ValuePtr Marker = Value::Make(ValueKind::Unicode);
			Marker->Text = "UI_TEST_INVALID_RECORD";
			Invalid->Set("ui_test_marker", Marker);
			Vehicles->Set(Id, Invalid);
			Copy.SetDirty(true);
			Check(FileSystem::weakly_canonical(Arguments[2]) != FileSystem::weakly_canonical(Arguments[3]),
				  "UI fixture must use a separate output file");
			Copy.Save(Arguments[3]);
			Check(FileIO::Sha256File(Arguments[2]) == SourceHash,
				  "Preparing a UI fixture changed its input save");
			std::cout << "Invalid UI fixture created; inventory id " << Id << '\n';

			return 0;
		}

		if (ArgumentCount == 8 && std::wstring_view(Arguments[1]) == L"--verify-ui-save")
		{
			Catalog Catalogue;
			Catalogue.Scan(Arguments[2]);
			CrewCatalog Names;
			Names.Scan(Catalogue);
			SaveGame Before, After;
			Before.Open(Arguments[3]);
			After.Open(Arguments[4]);
			long long XpId = std::stoll(Arguments[5]);
			unsigned long long Xp = std::stoull(Arguments[6]);
			unsigned long long Recruited = std::stoull(Arguments[7]);
			Check(!Before.IsLegacyJson() && !After.IsLegacyJson(),
				  "UI save audit requires modern save copies");
			Check(Before.GetRoot()->Pairs.size() == After.GetRoot()->Pairs.size(),
				  "UI operations changed unrelated account fields");

			for (const std::pair<ValuePtr, ValuePtr>& Pair : Before.GetRoot()->Pairs)
			{
				const ValuePtr& Key = Pair.first;
				const ValuePtr& Value = Pair.second;

				if (Key->Text != "tankmen" && Key->Text != "nextTmanInvID")
				{
					Check(Pickle::Equal(Value, After.GetRoot()->Get(Key->Text)),
						  "UI crew operations changed other account or vehicle data");
				}

			}

			ValuePtr OldCrew = Before.GetRoot()->Get("tankmen"), NewCrew = After.GetRoot()->Get("tankmen");
			Check(OldCrew && NewCrew && NewCrew->Pairs.size() == OldCrew->Pairs.size() + Recruited,
				  "UI recruitment changed the wrong number of crew records");
			Check(OldCrew->Get(XpId) != nullptr, "UI XP target is absent from the original save");

			for (const std::pair<ValuePtr, ValuePtr>& Pair : OldCrew->Pairs)
			{
				const ValuePtr& Key = Pair.first;
				const ValuePtr& Record = Pair.second;

				ValuePtr Updated = NewCrew->Get(Key->AsInt());
				Check(Updated != nullptr, "UI operations removed an existing crew member");

				if (Key->AsInt() != XpId)
				{
					Check(Pickle::Equal(Record, Updated), "UI XP operation changed another crew member");
					continue;
				}

				std::string OldText = Record->Get("compDescr")->Text,
							NewText = Updated->Get("compDescr")->Text;
				CrewInfo Info = CrewDescriptor::Parse(Bytes(NewText.begin(), NewText.end()));
				Check(Info.FreeXp == Xp && OldText.size() == NewText.size(),
					  "UI XP value did not survive writing and reopening");

				for (size_t I = 0; I < OldText.size(); ++I)
				{
					if (I < Info.PassportOffset + 6 || I >= Info.PassportOffset + 10)
					{
						Check(OldText[I] == NewText[I],
							  "UI XP operation changed skills, passport or proficiency");
					}

				}

				ValuePtr Expected = Pickle::Read(Pickle::Write(Record));
				Expected->Set("compDescr", Updated->Get("compDescr"));
				Check(Pickle::Equal(Expected, Updated), "UI XP operation changed unrelated crew data");
			}

			for (const std::pair<ValuePtr, ValuePtr>& Pair : NewCrew->Pairs)
			{
				const ValuePtr& Key = Pair.first;
				const ValuePtr& Record = Pair.second;

				if (!OldCrew->Get(Key->AsInt()))
				{
					std::string Text = Record->Get("compDescr")->Text;
					CrewInfo Info = CrewDescriptor::Parse(Bytes(Text.begin(), Text.end()));
					Vehicle const* Vehicle =
						Catalogue.ByCd((uint32_t(Info.Vehicle) << 8) | (uint32_t(Info.Nation) << 4) | 1);
					Check(Vehicle && Names.GroupFor(Info),
						  "UI recruitment produced an unresolved vehicle or identity");
					std::vector<int> Roles = Barracks::VehicleRoles(Catalogue, *Vehicle);
					Check(std::find(Roles.begin(), Roles.end(), Info.Role) != Roles.end(),
						  "UI recruitment selected an invalid primary role");
					Check(Record->Get("vehicle") && Record->Get("vehicle")->AsInt() == 0,
						  "UI recruitment did not place crew in barracks");
					Check(Info.Skills == std::vector<uint8_t>{Names.GetBrotherhoodSkill()} &&
							  Info.LastSkillLevel == 100 && Info.FreeSkills == 1 &&
							  Info.EfficiencyXp == 100000,
						  "UI-recruited crew lacks full proficiency or gifted 100% Brothers in Arms");
				}

			}

			std::cout << "UI save verified: selected crew XP " << Xp << ", " << Recruited
					  << " barracks recruits; other account, crew and vehicle data preserved; " << Assertions
					  << " assertions passed\n";

			return 0;
		}

		if (ArgumentCount == 3 && std::wstring_view(Arguments[1]) == L"--benchmark")
		{
			BenchmarkPerformance(Arguments[2]);
			return 0;
		}

		if (ArgumentCount == 3 && std::wstring_view(Arguments[1]) == L"--verify-cache-copy")
		{
			FileSystem::path Source = Arguments[2];
			Bytes Original = FileIO::Read(Source, 512ull * 1024 * 1024);
			std::string OriginalHash = FileIO::Sha256File(Source);
			FileSystem::file_time_type OriginalTime = FileSystem::last_write_time(Source);
			FileSystem::path FixtureRoot = Output / "cache-file-copy";
			FileSystem::path Copy = FixtureRoot / "data.wgpdc";
			FileIO::Write(Copy, Original);
			GameDataCache Cache(FixtureRoot);
			Check(Cache.Refresh().Method == GameCacheMethod::Invalidated,
				  "A real cache copy could not be invalidated without the client");
			Check(!FileSystem::exists(Copy), "A real cache copy remained after invalidation");
			Check(!FileSystem::exists(FixtureRoot / "win64") && !FileSystem::exists(FixtureRoot / "PDC"),
				  "Invalidation created client runtime directories");
			Cache.Restore();
			Check(FileIO::Read(Copy, 512ull * 1024 * 1024) == Original,
				  "Rollback did not restore every byte of a real cache copy");
			Check(FileIO::Sha256File(Copy) == OriginalHash,
				  "Restored real cache copy has a different SHA-256");
			Check(FileIO::Sha256File(Source) == OriginalHash &&
					  FileSystem::last_write_time(Source) == OriginalTime,
				  "Copy-only verification changed the original cache");
			std::cout << "Real cache copy invalidation and rollback verified without the client; "
					  << Assertions << " assertions\n";

			return 0;
		}

		if (ArgumentCount == 3 && std::wstring_view(Arguments[1]) == L"--verify-cache")
		{
			Bytes Original = FileIO::Read(Arguments[2], 512ull * 1024 * 1024);
			ValuePtr Root = Pickle::Read(Original, 512ull * 1024 * 1024);
			Check(Root->Get("version") && Root->Get("version")->Kind == ValueKind::Tuple,
				  "Real native cache has no client version");
			ValuePtr Entries = Root->Get("data");
			Check(Entries && Entries->Kind == ValueKind::List, "Real native cache has no providers");

			for (char const* Name : {"vehicles_list", "vehicles_cache", "gui_items_params_cache"})
			{
				Check(std::any_of(Entries->Items.begin(), Entries->Items.end(),
								  std::bind_front(HasFixtureLabel, Name)),
					  "Real native output has a missing or empty vehicle provider");
			}

			Bytes Roundtrip = Pickle::Write(Root);
			Check(Pickle::Equal(Root, Pickle::Read(Roundtrip, 512ull * 1024 * 1024)),
				  "Native cache provider payloads changed during non-executing inspection");
			std::cout << "Real native cache verified read-only; " << Assertions << " assertions\n";

			return 0;
		}

		if (ArgumentCount > 2 && std::wstring_view(Arguments[1]) == L"--inspect")
		{
			Catalog Catalogue;
			Catalogue.Scan(Arguments[2]);

			for (Vehicle const& Vehicle : Catalogue.GetVehicles())
			{
				for (int Index = 3; Index < ArgumentCount; ++Index)
				{
					if (TextUtils::Lower(Vehicle.Name + " " + Vehicle.DisplayName)
							.find(TextUtils::Lower(TextUtils::Utf8(Arguments[Index]))) != std::string::npos)
					{
						FileIO::WriteText(Output / TextUtils::Wide(Vehicle.Model + ".xml"),
										  Catalogue.LoadDefinition(Vehicle).Xml());
						std::cout << Vehicle.Name << "\t" << Vehicle.DisplayName << '\n';
					}

				}

			}

			std::cout << "Inspection output: " << FileIO::PathUtf8(Output) << '\n';

			return 0;
		}

		TestFormats();
		TestBarracksAndCleanup();
		TestDefinitionStructure();
		TestFilteredValues();
		TestResourceIndexPaths();
		TestWorkspace();
		TestSharedComponentDependencies();
		TestNativeDefaults();
		TestInvalidPackages();
		TestInterruptedWrites();
		TestGameCacheRefresh();
		TestCacheInvalidation();
		TestCacheRollbackAfterFinalizationFailure();
		TestSevenVersusSevenRentals();
		TestNativeMechanismValues();
		TestNumericParameterTypes();
		TestVehicleModesAndFilters();
		TestParameterPresentation();
		TestPendingLifetime();
		TestBaselineImport();
		TestRunningGameGuard();
		if (ArgumentCount > 1)
		{
			TestInstallation(Arguments[1], ArgumentCount > 2 ? Arguments[2] : L"");
		}

		std::cout << "Verification output: " << FileIO::PathUtf8(Output) << "\n";
		std::cout << Assertions << " assertions passed\n";

		return 0;
	}
	catch (std::exception const& Error)
	{
		std::cerr << "FAILED after " << Assertions << ": " << Error.what() << '\n';
		return 1;
	}
}
