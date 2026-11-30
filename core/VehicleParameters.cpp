#include "VehicleParameters.h"
#include <cctype>
#include <sstream>
#include <cmath>
#include <iomanip>
#include <numeric>

static std::string FormatNumber(double Number)
{
	std::ostringstream Result;
	Result << std::setprecision(9) << Number;
	return Result.str();
}

static std::string FormatNumbers(std::vector<double> const& Numbers)
{
	std::string Result;
	for (double Number : Numbers)
	{
		Result += (Result.empty() ? "" : " ") + FormatNumber(Number);
	}

	return Result;
}

static bool HasTaxonomyTag(std::string const& Tags, std::string const& Token)
{
	for (unsigned long long At = Tags.find(Token); At != Tags.npos; At = Tags.find(Token, At + 1))
	{
		if ((!At || std::isspace(static_cast<unsigned char>(Tags[At - 1]))) &&
			(At + Token.size() == Tags.size() ||
			 std::isspace(static_cast<unsigned char>(Tags[At + Token.size()]))))
		{
			return true;
		}

	}

	return false;
}

static void IndexFieldRules(YAML::Node const& Source, std::unordered_map<std::string, YAML::Node>& Target)
{
	if (Source.IsMap())
	{
		for (YAML::detail::iterator_value Entry : Source)
		{
			Target.emplace(Entry.first.as<std::string>(), Entry.second);
		}

	}
}

static std::vector<double> ParseNumbers(std::string const& Text)
{
	std::istringstream Stream(Text);
	std::vector<double> Values;
	double Number;

	while (Stream >> Number)
	{
		if (!std::isfinite(Number))
		{
			throw std::runtime_error("Use finite numbers");
		}

		Values.push_back(Number);
	}

	if (!Stream.eof() || Values.empty())
	{
		throw std::runtime_error("A numeric value is required");
	}

	return Values;
}

static void ReadMechanismFlags(bool& Clip, bool& Burst, bool& Automatic, bool& Double, Section const& Node,
							   bool InGun)
{
	std::string Name = TextUtils::Lower(Node.Name);
	InGun |= Name == "guns";

	if (InGun)
	{
		Clip |= Name == "clip" || Name == "clipshellcount";
		Burst |= Name == "burst" || Name == "burstshellcount";
		Automatic |= Name.starts_with("autoreload");
		Double |= Name.find("doublegun") != Name.npos || Name.find("dualgun") != Name.npos;
	}

	for (Section const& Child : Node.Children)
	{
		ReadMechanismFlags(Clip, Burst, Automatic, Double, Child, InGun);
	}
}

static void ReadTaxonomyTokens(YAML::Node const& Node, char const* Key, std::vector<std::string>& Values)
{
	for (YAML::detail::iterator_value Value : Node[Key])
	{
		Values.push_back(Value.as<std::string>());
	}
}

int Vehicle::ClassFromTags(std::string const& Tags)
{
	static std::string_view const Classes[] = {"lighttank", "mediumtank", "heavytank", "at-spg", "spg"};
	std::string Text = TextUtils::Lower(Tags);
	for (int Index = 0; Index < 5; ++Index)
	{
		if (Text.find(Classes[Index]) != Text.npos)
		{
			return Index + 1;
		}

	}

	return 0;
}

VehicleListing const& VehicleListIndex::At(size_t Index) const
{
	return Entries.at(Index);
}

void VehicleListIndex::Refresh(Catalog const& Catalogue, VehicleWorkspace& Workspace,
							   ParameterDefinitions const& Rules)
{
	if (Source == &Catalogue && Data == Catalogue.GetVehicles().data() && Revision == Workspace.Revision() &&
		Entries.size() == Catalogue.GetVehicles().size())
	{
		return;
	}

	Entries.assign(Catalogue.GetVehicles().size(), {});
	std::vector<bool> Ready(Entries.size());

	for (size_t Index = 0; Index < Entries.size(); ++Index)
	{
		Vehicle const& Vehicle = Catalogue.GetVehicles()[Index];
		::Vehicle const* Base = Catalogue.ModeBase(Vehicle);
		size_t Family = Base ? size_t(Base - Catalogue.GetVehicles().data()) : Index;
		::Vehicle const& Subject = Catalogue.GetVehicles()[Family];

		if (!Ready[Family])
		{
			Section* Metadata =
				Subject.ListPath.empty()
					? nullptr
					: Workspace.Document(Subject.ListPath).Current.GetRoot().Child(Subject.Model);
			VehicleListing& Entry = Entries[Family];
			Entry.Tier = Subject.Tier;

			if (Metadata)
			{
				try
				{
					Entry.Tier = std::stoi(Metadata->Text("level", std::to_string(Subject.Tier)));
				}
				catch (std::exception const&)
				{
				}
			}

			Entry.Tags = Metadata ? Metadata->Text("tags", Subject.Tags) : Subject.Tags;
			Entry.Class = Vehicle::ClassFromTags(Entry.Tags);
			Entry.Category = Rules.Classify(Subject, Metadata, &Catalogue);
			Ready[Family] = true;
		}

		VehicleListing Entry = Entries[Family];
		Entry.Index = Index;
		Entry.Family = Family;
		Entry.Search = TextUtils::Lower(Vehicle.Name + " " + Vehicle.DisplayName + " " + Entry.Tags + " " +
										std::to_string(Entry.Tier) + " " + std::to_string(Vehicle.TypeCd) +
										" " + std::to_string(Subject.TypeCd));
		Entries[Index] = std::move(Entry);
	}

	for (int Order = 0; Order < 3; ++Order)
	{
		Orders[Order] = Catalogue.Search("");
		Catalogue.SortForDisplay(Orders[Order], Order,
								 std::bind_front(&VehicleListIndex::DisplayTier, this, std::cref(Catalogue)));
	}

	Source = &Catalogue;
	Data = Catalogue.GetVehicles().data();
	Revision = Workspace.Revision();
}

bool VehicleListIndex::Matches(size_t Index, VehicleFilter const& Filter) const
{
	VehicleListing const& Entry = Entries.at(Index);
	return (Filter.Nation < 0 || Source->GetVehicles()[Entry.Family].NationId == Filter.Nation) &&
		   (!Filter.Tier || Entry.Tier == Filter.Tier) && (!Filter.Class || Entry.Class == Filter.Class) &&
		   Entry.Category.MatchesFilter(Filter.Kind) &&
		   (Filter.Search.empty() || Entry.Search.find(TextUtils::Lower(Filter.Search)) != Entry.Search.npos);
}

std::vector<size_t> VehicleListIndex::Select(VehicleFilter const& Filter) const
{
	std::vector<size_t> Result;
	for (unsigned long long Index : Orders[std::clamp(Filter.Order, 0, 2)])
	{
		if (Matches(Index, Filter))
		{
			Result.push_back(Index);
		}

	}

	return Result;
}

int VehicleListIndex::DisplayTier(Catalog const& Catalogue, Vehicle const& Vehicle) const
{
	return Entries[size_t(&Vehicle - Catalogue.GetVehicles().data())].Tier;
}

class ParameterDefinitions::EditorFieldFilter
{
	std::unordered_map<std::string, YAML::Node> const& FieldRules;

public:
	explicit EditorFieldFilter(std::unordered_map<std::string, YAML::Node> const& Rules) : FieldRules(Rules)
	{
	}

	bool operator()(Section const& Node, std::string const& DisplayPath, DocumentScope const& Scope) const;
};

bool ParameterDefinitions::EditorFieldFilter::operator()(Section const& Node, std::string const& DisplayPath,
														 DocumentScope const& Scope) const
{
	if (Scope.Component == "radios" || Scope.Component == "fuelTanks")
	{
		return false;
	}

	std::string Path = TextUtils::Lower(DisplayPath);

	for (char const* Token :
		 {"/models", "/hittester", "/customization", "/traces", "/spline", "/exhaust", "/swinging", "/emblem",
		  "/armor/", "/turretpositions", "/physicaltracks", "/tracknodes", "/tracks/", "/wheels",
		  "/groundnodes", "/aodecals", "/camouflage/"})
	{
		if (Path.find(Token) != Path.npos)
		{
			return false;
		}

	}

	return !Node.Children.empty() || FieldRules.contains(Node.Name) || Path.find("/mechanics/") != Path.npos;
}

ParameterDefinitions::ParameterDefinitions(FileSystem::path const& Path) : Definitions(YamlFile::Read(Path))
{
	if (Definitions["schema"].as<int>() != 1 || !Definitions["fields"].IsMap() ||
		!Definitions["taxonomy"].IsMap())
	{
		throw std::runtime_error("Unsupported parameter definitions YAML");
	}

	FileSystem::path Evidence = Path.parent_path() / L"vehicles.yaml";

	if (FileSystem::is_regular_file(Evidence))
	{
		YAML::Node Data = YamlFile::Read(Evidence, 2 * 1024 * 1024);
		std::unordered_map<std::string, std::string> Sources;
		if (YAML::Node Entries = Data["sources"]; Entries.IsMap())
		{
			for (YAML::detail::iterator_value Entry : Entries)
			{
				Sources.emplace(Entry.first.as<std::string>(), Entry.second.as<std::string>());
			}

		}

		if (YAML::Node Entries = Data["vehicles"]; Entries.IsMap())
		{
			for (YAML::detail::iterator_value Entry : Entries)
			{
				decltype(Sources)::const_iterator Source =
					Sources.find(Entry.second["source"].as<std::string>(""));
				Availability.emplace(Entry.first.as<std::string>(),
									 AvailabilityRecord{Entry.second["status"].as<std::string>("unverified"),
														Source != Sources.end() ? Source->second : ""});
			}

		}

	}

	IndexFieldRules(Definitions["fields"], FieldRules);
	IndexFieldRules(Definitions["mechanic_fields"], MechanicRules);
	for (YAML::detail::iterator_value Entry : Definitions["mechanic_modifiers"])
	{
		ModifierRules.emplace(TextUtils::Lower(Entry.first.as<std::string>()), Entry.second);
	}

	for (YAML::detail::iterator_value Rule : Definitions["field_overrides"])
	{
		FieldOverrides[Rule["field"].as<std::string>()].push_back(Rule);
	}

	CompileTaxonomyRule("rental", RentalRule);
	CompileTaxonomyRule("other", OtherRule);
}

std::vector<ParameterInfo> ParameterDefinitions::Build(VehicleWorkspace& Workspace, Vehicle const& Vehicle,
													   bool Chinese) const
{
	std::vector<ParameterInfo> Result;

	for (VehicleValue const& Field : Workspace.Values(Vehicle, EditorFieldFilter(FieldRules)))
	{
		if (Field.ReadOnly)
		{
			continue;
		}

		std::string Path = TextUtils::Lower(Field.DisplayPath);
		bool IsMechanic = Path.find("/mechanics/") != Path.npos;
		DataSection const& Document = Workspace.Document(Field.Document).Current;
		Section const& Node = VehicleWorkspace::Resolve(Document, Field.Address);
		YAML::Node Rule(YAML::NodeType::Undefined);
		if (decltype(FieldRules)::const_iterator Found = FieldRules.find(Node.Name);
			Found != FieldRules.end())
		{
			Rule.reset(Found->second);
		}

		if (IsMechanic)
		{
			if (decltype(MechanicRules)::const_iterator Found = MechanicRules.find(Node.Name);
				Found != MechanicRules.end())
			{
				Rule.reset(Found->second);
			}

		}

		if (!Rule)
		{
			if (!IsMechanic)
			{
				continue;
			}

			if (Field.Value != "true" && Field.Value != "false")
			{
				try
				{
					(void)ParseNumbers(Field.Value);
				}
				catch (std::exception const&)
				{
					continue;
				}
			}

		}

		if (Field.Value.empty())
		{
			continue;
		}

		std::string CategoryName = CategoryForPath(Field, Path);
		YAML::Node Modifier;
		std::string Operation, ModifierAttribute;

		if (IsMechanic && Node.Name == "value")
		{
			NodeAddress ParentAddress = Field.Address;
			ParentAddress.pop_back();
			Section const& Parent = VehicleWorkspace::Resolve(Document, ParentAddress);
			ModifierAttribute = Parent.Text("name");
			std::string Attribute = TextUtils::Lower(ModifierAttribute);
			Operation = Parent.Name;

			if (decltype(ModifierRules)::const_iterator Found = ModifierRules.find(Attribute);
				Found != ModifierRules.end())
			{
				Modifier.reset(Found->second);
				CategoryName = Modifier["category"].as<std::string>();
			}

		}

		decltype(FieldOverrides)::const_iterator Overrides = FieldOverrides.find(Node.Name);

		if (Overrides != FieldOverrides.end())
		{
			for (YAML::Node Override : Overrides->second)
			{
				if (Override["category"] && Override["category"].as<std::string>() != CategoryName)
				{
					continue;
				}

				if (Override["suffix"] && !Field.DisplayPath.ends_with(Override["suffix"].as<std::string>()))
				{
					continue;
				}

				if (Override["contains"] &&
					Field.DisplayPath.find(Override["contains"].as<std::string>()) == std::string::npos)
				{
					continue;
				}

				Rule.reset(Override);
				break;
			}

		}

		char const* Language = Chinese ? "zh" : "en";
		std::string Label = Rule && Rule[Language] ? Rule[Language].as<std::string>() : Node.Name;
		std::string Help = Rule && Rule[Chinese ? "help_zh" : "help_en"]
							   ? Rule[Chinese ? "help_zh" : "help_en"].as<std::string>()
							   : Definitions[Chinese ? "fallback_zh" : "fallback_en"].as<std::string>();

		if (Modifier.IsMap())
		{
			Label = Modifier[Language].as<std::string>();
			YAML::Node Presentation =
				Definitions["presentation"][Operation == "mul" ? "modifier_multiplier" : "modifier_addition"];
			Label += Presentation[Language].as<std::string>();
			Help = Presentation[Chinese ? "help_zh" : "help_en"].as<std::string>();
			Help += "\n" + ModifierAttribute;
		}

		Help += "\n" + Field.Document + Field.DisplayPath;
		VehicleValue DisplayField = Field;
		NamedAddress Names = VehicleWorkspace::Names(Document, Field.Address);

		for (size_t Index = 0; Index + 1 < Names.size(); ++Index)
		{
			if (Names[Index].Name == "engines" || Names[Index].Name == "chassis" ||
				Names[Index].Name == "guns" || Names[Index].Name == "shots" ||
				Names[Index].Name.starts_with("turrets"))
			{
				DisplayField.Module = Names[Index + 1].Name;
			}

			if (Names[Index].Name == "mechanics")
			{
				YAML::Node Group = Definitions["mechanic_names"][Names[Index + 1].Name];
				DisplayField.Module = Group ? Group[Language].as<std::string>() : Names[Index + 1].Name;
			}

		}

		ParameterInfo Info{std::move(DisplayField), std::move(CategoryName), std::move(Label),
						   std::move(Help)};

		if (Node.Name == "rate" && (Path.find("/clip/") != Path.npos || Path.find("/burst/") != Path.npos))
		{
			Info.Transform = ParameterTransform::ShotInterval;
			Info.Label = Definitions["presentation"]["shot_interval"][Language].as<std::string>();
			Info.Help = Definitions["presentation"]["shot_interval"][Chinese ? "help_zh" : "help_en"]
							.as<std::string>() +
						"\n" + Field.DisplayPath;
		}

		if (Node.Name == "reloadTime")
		{
			NodeAddress Parent = Field.Address;
			Parent.pop_back();
			Section const& Gun = VehicleWorkspace::Resolve(Document, Parent);
			bool Magazine = Gun.Child("clip") != nullptr;
			bool Automatic = Gun.Child("autoreload") != nullptr;

			for (DocumentScope const& Scope : Workspace.VehicleScopes(Vehicle))
			{
				if (Scope.Component == "guns" && Scope.Module == Info.Field.Module)
				{
					Section const& Shared =
						VehicleWorkspace::Resolve(Workspace.Document(Scope.Path).Current, Scope.Root);
					Magazine |= Shared.Child("clip") != nullptr;
					Automatic |= Shared.Child("autoreload") != nullptr;
				}

			}

			if (Magazine && !Automatic && Path.find("/autoreload/") == Path.npos)
			{
				Info.Label = Definitions["presentation"]["magazine_reload"][Language].as<std::string>();
			}

			if (Path.find("/autoreload/") != Path.npos)
			{
				ParameterInfo Total = Info;
				Total.Transform = ParameterTransform::TotalReload;
				Total.Label = Definitions["presentation"]["total_autoreload"][Language].as<std::string>();
				Total.Help = Definitions["presentation"]["total_autoreload"][Chinese ? "help_zh" : "help_en"]
								 .as<std::string>() +
							 "\n" + Field.DisplayPath;
				Result.push_back(std::move(Total));
			}

		}

		if (Node.Name == "minPitch" || Node.Name == "maxPitch")
		{
			std::vector<double> Numbers = ParseNumbers(Field.Value);
			bool Profile = Numbers.size() >= 4 && Numbers.size() % 2 == 0 &&
						   std::abs(Numbers.front()) < 1e-6 &&
						   std::abs(Numbers[Numbers.size() - 2] - 1) < 1e-6;
			for (size_t Index = 2; Profile && Index < Numbers.size(); Index += 2)
			{
				Profile &= Numbers[Index] >= Numbers[Index - 2] && Numbers[Index] <= 1;
			}

			if (Profile || Numbers.size() == 1)
			{
				std::map<double, std::vector<size_t>> Groups;
				for (size_t Index = Profile ? 1 : 0; Index < Numbers.size(); Index += 2)
				{
					Groups[Numbers[Index]].push_back(Index);
				}

				for (const std::pair<double const, std::vector<size_t>>& Pair : Groups)
				{
					const std::vector<size_t>& Indices = Pair.second;

					ParameterInfo AngleInfo = Info;
					AngleInfo.Transform = ParameterTransform::PitchAngles;
					AngleInfo.Components = Indices;
					AngleInfo.InvertAngleSign = Node.Name == "minPitch";
					char const* Key = AngleInfo.InvertAngleSign ? "elevation" : "depression";
					AngleInfo.Label = Definitions["presentation"][Key][Language].as<std::string>();

					if (Groups.size() > 1)
					{
						AngleInfo.Label +=
							" · " + std::to_string(Indices.size()) +
							Definitions["presentation"]["angle_nodes"][Language].as<std::string>();
					}

					AngleInfo.Help =
						Definitions["presentation"][Key][Chinese ? "help_zh" : "help_en"].as<std::string>() +
						"\n" + Field.DisplayPath;
					Result.push_back(std::move(AngleInfo));
				}

				continue;
			}

		}

		Result.push_back(std::move(Info));
	}

	return Result;
}

std::string ParameterDefinitions::Category(VehicleValue const& Field) const
{
	return CategoryForPath(Field, TextUtils::Lower(Field.DisplayPath));
}

VehicleCategory ParameterDefinitions::Classify(Vehicle const& Vehicle, Section const* Metadata,
											   Catalog const* Catalogue) const
{
	if (::Vehicle const* Base = Catalogue ? Catalogue->ModeBase(Vehicle) : nullptr)
	{
		if (Metadata && Metadata->Name == Base->Model)
		{
			return Classify(*Base, Metadata, Catalogue);
		}

		if (Resource const* Resource = Catalogue->GetResources().Find(Base->ListPath))
		{
			DataSection List = DataSection::Parse(Resource->Read());
			return Classify(*Base, List.GetRoot().Child(Base->Model), Catalogue);
		}

		return Classify(*Base, nullptr, Catalogue);
	}

	std::string Name = TextUtils::Lower(Vehicle.Model),
				Tags = TextUtils::Lower(Metadata ? Metadata->Text("tags", Vehicle.Tags) : Vehicle.Tags);
	std::string DisplayName = TextUtils::Lower(Vehicle.DisplayName);
	if (TextUtils::Lower(Vehicle.Name).find("7x7") != std::string::npos || Name.find("7x7") != Name.npos ||
		DisplayName.find("7x7") != DisplayName.npos)
	{
		return {"unavailable", true, "rental", "7v7"};
	}

	if (!Vehicle.Listed || !Vehicle.Enabled || Vehicle.Conflict || Name.ends_with("_siege_mode"))
	{
		return {"unavailable", true, "copy", ""};
	}

	decltype(Availability)::const_iterator Evidence = Availability.find(Vehicle.Name);
	std::string Status = Evidence != Availability.end() ? Evidence->second.Status : "unverified";
	std::string Source = Evidence != Availability.end() ? Evidence->second.Source : "";
	bool Rental = MatchesTaxonomyRule(Name, Tags, DisplayName, Vehicle.Extension, RentalRule),
		 Other = MatchesTaxonomyRule(Name, Tags, DisplayName, Vehicle.Extension, OtherRule);

	if (Catalogue && Name.ends_with("_fl"))
	{
		std::string Base = Vehicle.Name.substr(0, Vehicle.Name.size() - 3);
		Rental |= Catalogue->ByName(Base) != nullptr;
	}

	if (Status == "available" || Status == "base_variant")
	{
		Rental = Other = false;
	}

	if (Status == "rental" || (Status == "unverified" && Rental))
	{
		return {"unavailable", true, "rental", Source};
	}

	if (Status == "test" || Status == "copy" || (Status == "unverified" && Other))
	{
		return {"unavailable", true, Status == "test" ? "test" : "copy", Source};
	}

	bool Premium = Tags.find("premium") != Tags.npos;
	bool Reward = Tags.find("special") != Tags.npos || Tags.find("reward") != Tags.npos;
	Section const* Price = Metadata ? Metadata->Child("price") : nullptr;
	if (Reward || (Premium && Price && !Price->Child("gold")))
	{
		return {"reward", false, Status, Source};
	}

	if (Price && Price->Child("gold"))
	{
		return {"gold", false, Status, Source};
	}

	if (Premium)
	{
		return {"reward", false, Status, Source};
	}

	return {"silver", false, Status, Source};
}

std::string ParameterDefinitions::Mechanism(DataSection const& Document)
{
	bool Clip{}, Burst{}, Automatic{}, Double{};

	ReadMechanismFlags(Clip, Burst, Automatic, Double, Document.GetRoot(), false);
	if (Double)
	{
		return "double";
	}

	if (Automatic)
	{
		return "autoreload";
	}

	if (Burst)
	{
		return "burst";
	}

	if (Clip)
	{
		return "magazine";
	}

	return "single";
}

std::string ParameterDefinitions::DisplayValue(ParameterInfo const& Info, std::string const& Stored)
{
	if (Info.Transform == ParameterTransform::Raw)
	{
		return Stored;
	}

	std::vector<double> Values = ParseNumbers(Stored);
	if (Info.Transform == ParameterTransform::ShotInterval)
	{
		return FormatNumber(60.0 / Values.at(0));
	}

	if (Info.Transform == ParameterTransform::TotalReload)
	{
		return FormatNumber(std::accumulate(Values.begin(), Values.end(), 0.0));
	}

	double Angle = Values.at(Info.Components.at(0));

	return FormatNumber(Info.InvertAngleSign ? -Angle : Angle);
}

std::string ParameterDefinitions::StoredValue(ParameterInfo const& Info, std::string const& Input,
											  std::string const& Current)
{
	if (Info.Transform == ParameterTransform::Raw)
	{
		return Input;
	}

	std::vector<double> InputValues = ParseNumbers(Input);
	if (InputValues.size() != 1)
	{
		throw std::runtime_error("Enter one numeric value");
	}

	double Number = InputValues[0];

	if (Info.Transform == ParameterTransform::ShotInterval)
	{
		if (Number <= 0)
		{
			throw std::runtime_error("The interval must be greater than zero");
		}

		return FormatNumber(60.0 / Number);
	}

	std::vector<double> Values = ParseNumbers(Current);

	if (Info.Transform == ParameterTransform::TotalReload)
	{
		double Total = std::accumulate(Values.begin(), Values.end(), 0.0);
		if (Number <= 0 || Total <= 0)
		{
			throw std::runtime_error("Reload duration must be positive");
		}

		for (double& Value : Values)
		{
			Value *= Number / Total;
		}

	}
	else
	{
		if (std::abs(Number) > 90)
		{
			throw std::runtime_error("The pitch angle must be between -90 and 90 degrees");
		}

		for (unsigned long long Index : Info.Components)
		{
			Values.at(Index) = Info.InvertAngleSign ? -Number : Number;
		}

	}

	return FormatNumbers(Values);
}

std::string ParameterDefinitions::CategoryForPath(VehicleValue const& Field,
												  std::string const& LowerPath) const
{
	if (LowerPath == "/hull/maxhealth")
	{
		return "vehicle";
	}

	if (Field.Component == "shells" || LowerPath.find("/shots/") != LowerPath.npos)
	{
		return "shell";
	}

	if (LowerPath.find("/mechanics/") != LowerPath.npos)
	{
		std::string Leaf = LowerPath.substr(LowerPath.find_last_of('/') + 1);
		for (YAML::detail::iterator_value Rule : Definitions["mechanic_field_categories"])
		{
			if (Leaf == Rule.first.as<std::string>())
			{
				return Rule.second.as<std::string>();
			}

		}

		for (YAML::detail::iterator_value Rule : Definitions["mechanic_categories"])
		{
			if (LowerPath.find("/" + TextUtils::Lower(Rule.first.as<std::string>()) + "/") != LowerPath.npos)
			{
				return Rule.second.as<std::string>();
			}

		}

		return "vehicle";
	}

	if (Field.Component == "guns" || LowerPath.find("/guns/") != LowerPath.npos)
	{
		return "gun";
	}

	if (Field.Component == "engines" || LowerPath.find("/engines/") != LowerPath.npos)
	{
		return "engine";
	}

	if (Field.Component == "chassis" || LowerPath.find("/chassis/") != LowerPath.npos ||
		LowerPath.starts_with("/hull/"))
	{
		return "chassis";
	}

	if (Field.Component == "turrets" || LowerPath.find("/turrets") != LowerPath.npos)
	{
		return "turret";
	}

	return "vehicle";
}

void ParameterDefinitions::CompileTaxonomyRule(char const* Name, TaxonomyRule& Rule)
{
	YAML::Node Node = Definitions["taxonomy"][Name];
	ReadTaxonomyTokens(Node, "name_suffixes", Rule.Suffixes);
	ReadTaxonomyTokens(Node, "name_contains", Rule.Names);
	ReadTaxonomyTokens(Node, "tag_contains", Rule.Tags);
	ReadTaxonomyTokens(Node, "base_tag_contains", Rule.BaseTags);
	ReadTaxonomyTokens(Node, "display_prefixes", Rule.Prefixes);
}

bool ParameterDefinitions::MatchesTaxonomyRule(std::string const& Name, std::string const& Tags,
											   std::string const& DisplayName, bool Extension,
											   TaxonomyRule const& Rule) const
{
	for (std::string const& Token : Rule.Suffixes)
	{
		if (Name.ends_with(Token))
		{
			return true;
		}

	}

	for (std::string const& Token : Rule.Names)
	{
		if (Name.find(Token) != Name.npos)
		{
			return true;
		}

	}

	for (std::string const& Token : Rule.Tags)
	{
		if (HasTaxonomyTag(Tags, Token))
		{
			return true;
		}

	}

	// Enabled extension packs can register playable ports with their original test flags intact.
	if (!Extension)
	{
		for (std::string const& Token : Rule.BaseTags)
		{
			if (HasTaxonomyTag(Tags, Token))
			{
				return true;
			}

		}

	}

	for (std::string const& Token : Rule.Prefixes)
	{
		if (DisplayName.starts_with(Token))
		{
			return true;
		}

	}

	return false;
}
