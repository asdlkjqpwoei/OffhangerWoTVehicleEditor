#include "Barracks.h"
#include "VehicleParameters.h"
#include <tuple>

static bool CandidateComesBefore(RecruitCandidate const& A, RecruitCandidate const& B)
{
	return std::tie(A.Theme, A.Name, A.Key) < std::tie(B.Theme, B.Name, B.Key);
}

static bool CrewComesBefore(OwnedCrew const& A, OwnedCrew const& B)
{
	return std::tuple(A.VehicleId != 0,
			   A.VehicleId ? uint64_t(A.VehicleId) : uint64_t(A.TrainingCd),
			   CrewDescriptor::RoleOrder(A.Info.Role),
			   A.Id,
			   A.Key->Display()) < std::tuple(B.VehicleId != 0,
									   B.VehicleId ? uint64_t(B.VehicleId) : uint64_t(B.TrainingCd),
									   CrewDescriptor::RoleOrder(B.Info.Role),
									   B.Id,
									   B.Key->Display());
}

static ValuePtr* FindEntry(ValuePtr const& Table, ValuePtr const& Key)
{
	if (Table && Table->Kind == ValueKind::Dictionary)
	{
		for (std::pair<std::shared_ptr<Value>, std::shared_ptr<Value>>& Entry : Table->Pairs)
		{
			if (Pickle::Equal(Entry.first, Key))
			{
				return &Entry.second;
			}
		}
	}

	return nullptr;
}

static ValuePtr* Descriptor(SaveGame& Save, OwnedCrew const& Crew)
{
	ValuePtr* Entry = nullptr;

	if (Save.IsLegacyJson())
	{
		ValuePtr* Vehicle = FindEntry(Save.GetRoot()->Get("vehicles"), Crew.LegacyVehicleKey);
		Entry = Vehicle && *Vehicle ? FindEntry((*Vehicle)->Get("crew"), Crew.Key) : nullptr;
	}
	else
	{
		Entry = FindEntry(Save.GetRoot()->Get("tankmen"), Crew.Key);
	}

	if (Entry && *Entry && (*Entry)->Kind == ValueKind::Dictionary)
	{
		for (std::pair<std::shared_ptr<Value>, std::shared_ptr<Value>>& Pair : (*Entry)->Pairs)
		{
			if (Pair.first->Text == "compDescr")
			{
				return &Pair.second;
			}
		}
	}

	return Entry;
}

static void Detach(SaveGame& Save, OwnedCrew const& Crew)
{
	if (ValuePtr Vehicles = Save.GetRoot()->Get("vehicles"))
	{
		for (const std::pair<ValuePtr, ValuePtr>& Pair : Vehicles->Pairs)
		{
			const ValuePtr& Record = Pair.second;

			if (ValuePtr Seats = Record ? Record->Get("crew") : nullptr)
			{
				for (std::shared_ptr<Value>& Seat : Seats->Items)
				{
					if (Crew.Id > 0 && Seat && Seat->Kind != ValueKind::None && Seat->AsInt(-1) == Crew.Id)
					{
						Seat = Value::Make(ValueKind::None);
					}
				}
			}
		}
	}

	if (ValuePtr* Entry = FindEntry(Save.GetRoot()->Get("tankmen"), Crew.Key);
		Entry && *Entry && (*Entry)->Kind == ValueKind::Dictionary)
	{
		for (char const* Field : {"vehicle", "vehicleID", "vehicleInvID"})
		{
			if (std::string_view(Field) == "vehicle" || (*Entry)->Get(Field))
			{
				(*Entry)->Set(Field, Value::Number(0));
			}
		}
	}
}

static bool IsCrewEntry(ValuePtr const& Key, std::pair<ValuePtr, ValuePtr> const& Pair)
{
	return Pickle::Equal(Pair.first, Key);
}

static Bytes ReadDescriptor(ValuePtr const& Value, bool Legacy)
{
	if (!Value || (Value->Kind != ValueKind::Bytes && Value->Kind != ValueKind::Unicode))
	{
		throw std::runtime_error("Missing crew descriptor");
	}

	return Legacy ? BinaryData::Unbase64(Value->Text) : Bytes(Value->Text.begin(), Value->Text.end());
}

static void AppendRosterMember(std::vector<OwnedCrew>& Result,
	std::unordered_map<int64_t, OwnedVehicle> const& Garage,
	SaveGame const& Save,
	Catalog const& Vehicles,
	CrewCatalog const& Names,
	ValuePtr const& Key,
	ValuePtr const& Record,
	ValuePtr const& VehicleKey,
	int64_t VehicleId)
{
	OwnedCrew Row;
	Row.Key = Key;
	Row.LegacyVehicleKey = VehicleKey;
	Row.Id = Save.IsLegacyJson() ? 0 : Key->AsInt(-1);
	Row.VehicleId = VehicleId;

	if (!Save.IsLegacyJson() && !VehicleId && Record)
	{
		for (char const* Field : {"vehicle", "vehicleID", "vehicleInvID"})
		{
			if (ValuePtr Assigned = Record->Get(Field); Assigned && Garage.contains(Assigned->AsInt()))
			{
				Row.VehicleId = Assigned->AsInt();
				break;
			}
		}
	}

	try
	{
		ValuePtr Data = Record && Record->Kind == ValueKind::Dictionary ? Record->Get("compDescr") : Record;
		Row.Info = CrewDescriptor::Parse(ReadDescriptor(Data, Save.IsLegacyJson()), Save.IsLegacyJson());
		Row.Valid = Row.Info.Nation >= 0 && Row.Info.Nation < 11 && Row.Info.Role >= 1 && Row.Info.Role <= 5;
		Row.TrainingCd = (uint32_t(Row.Info.Vehicle) << 8) | (uint32_t(Row.Info.Nation) << 4) | 1;
		Row.Name = Names.NameFor(Row.Info);

		if (CrewGroup const* Group = Names.GroupFor(Row.Info))
		{
			Row.Theme = Group->Theme;
			Row.ThemeLabel = Group->ThemeLabel;

			if (Group->Special)
			{
				if (std::vector<Passport>::const_iterator Member =
						std::find(Group->Members.begin(), Group->Members.end(), Row.Info.Passport);
					Member != Group->Members.end())
				{
					Row.RecruitKey = Group->Key + ":" + std::to_string(Member - Group->Members.begin());
				}
			}
		}

		if (Vehicle const* Vehicle = Vehicles.ByCd(Row.TrainingCd))
		{
			Row.VehicleName = Vehicle->DisplayName;
			Row.Class = Vehicle::ClassFromTags(Vehicle->Tags);
		}
	}
	catch (std::exception const&)
	{
	}

	if (Row.Theme.empty())
	{
		Row.Theme = "unknown";
		Row.ThemeLabel = "unknown";
	}

	if (std::unordered_map<int64_t, OwnedVehicle>::const_iterator Found = Garage.find(Row.VehicleId);
		Found != Garage.end())
	{
		Row.MountedVehicle = Found->second.Display;
	}

	Result.push_back(std::move(Row));
}

static bool RoleComesBefore(int A, int B)
{
	return CrewDescriptor::RoleOrder(A) < CrewDescriptor::RoleOrder(B);
}

std::vector<RecruitCandidate> Barracks::Candidates(CrewCatalog const& Names)
{
	std::vector<RecruitCandidate> Result;
	std::unordered_map<std::string, size_t> ByKey;

	for (CrewGroup const& Group : Names.GetGroups())
	{
		for (size_t Member = 0,
					Count = Group.Special ? Group.Members.size() : std::min(size_t(1), Group.Members.size());
			Member < Count;
			++Member)
		{
			std::string Key = Group.Key + ":" + std::to_string(Member);

			if (!ByKey.contains(Key))
			{
				ByKey[Key] = Result.size();
				std::string Name = Member < Group.MemberNames.size() ? Group.MemberNames[Member] : "";
				Result.push_back({Key, Name.empty() ? Group.Label : Name, Group.Theme, Group.ThemeLabel});
				Result.back().Repeatable = !Group.Special;
			}

			Result[ByKey.at(Key)].Variants.push_back({Group.NationId,
				Group.Members[Member],
				Group.Female,
				Group.Premium,
				Group.AllowedRoles,
				Group.BoundVehicles});
		}
	}

	std::sort(Result.begin(), Result.end(), CandidateComesBefore);

	return Result;
}

std::vector<OwnedCrew> Barracks::Roster(
	SaveGame const& Save, Catalog const& Vehicles, CrewCatalog const& Names)
{
	std::vector<OwnedCrew> Result;

	if (!Save.GetRoot())
	{
		return Result;
	}

	std::unordered_map<int64_t, OwnedVehicle> Garage;
	std::unordered_map<int64_t, int64_t> Owners;

	for (OwnedVehicle const& Vehicle : Save.Inventory(Vehicles))
	{
		Garage.emplace(Vehicle.InventoryId, Vehicle);

		if (!Save.IsLegacyJson())
		{
			if (ValuePtr Seats = Vehicle.Record ? Vehicle.Record->Get("crew") : nullptr)
			{
				for (const std::shared_ptr<Value>& Seat : Seats->Items)
				{
					if (Seat && Seat->Kind != ValueKind::None && Seat->AsInt(-1) > 0)
					{
						Owners.try_emplace(Seat->AsInt(), Vehicle.InventoryId);
					}
				}
			}
		}
	}

	if (Save.IsLegacyJson())
	{
		for (OwnedVehicle const& Vehicle : Save.Inventory(Vehicles))
		{
			if (ValuePtr Seats = Vehicle.Record ? Vehicle.Record->Get("crew") : nullptr)
			{
				for (const std::pair<ValuePtr, ValuePtr>& Pair : Seats->Pairs)
				{
					const ValuePtr& Key = Pair.first;
					const ValuePtr& Record = Pair.second;

					AppendRosterMember(Result,
						Garage,
						Save,
						Vehicles,
						Names,
						Key,
						Record,
						Vehicle.InventoryKey,
						Vehicle.InventoryId);
				}
			}
		}
	}
	else if (ValuePtr Tankmen = Save.GetRoot()->Get("tankmen"))
	{
		for (const std::pair<ValuePtr, ValuePtr>& Pair : Tankmen->Pairs)
		{
			const ValuePtr& Key = Pair.first;
			const ValuePtr& Record = Pair.second;

			AppendRosterMember(Result,
				Garage,
				Save,
				Vehicles,
				Names,
				Key,
				Record,
				nullptr,
				Owners.contains(Key->AsInt(-1)) ? Owners.at(Key->AsInt(-1)) : 0);
		}
	}

	std::sort(Result.begin(), Result.end(), CrewComesBefore);

	return Result;
}

std::vector<int> Barracks::VehicleRoles(Catalog const& Vehicles, Vehicle const& Vehicle)
{
	std::vector<int> Roles;

	if (Resource const* Source = Vehicles.GetResources().Find(Vehicle.DefinitionPath))
	{
		DataSection Document = DataSection::Parse(Source->Read());

		if (Section* Crew = Document.GetRoot().Child("crew"))
		{
			for (Section const& Seat : Crew->Children)
			{
				if (int Role = CrewDescriptor::RoleId(Seat.Name);
					Role && std::find(Roles.begin(), Roles.end(), Role) == Roles.end())
				{
					Roles.push_back(Role);
				}
			}
		}
	}

	std::sort(Roles.begin(), Roles.end(), RoleComesBefore);

	return Roles;
}

void Barracks::Dismiss(SaveGame& Save, OwnedCrew const& Crew, bool FromAccount)
{
	if (!Save.GetRoot())
	{
		throw std::runtime_error("Open an account save first");
	}

	if (Save.IsLegacyJson() && !FromAccount)
	{
		throw std::runtime_error("0.9.22 has no independent barracks inventory");
	}

	ValuePtr Table = Save.GetRoot()->Get("tankmen");

	if (Save.IsLegacyJson())
	{
		ValuePtr* Vehicle = FindEntry(Save.GetRoot()->Get("vehicles"), Crew.LegacyVehicleKey);
		Table = Vehicle && *Vehicle ? (*Vehicle)->Get("crew") : nullptr;
	}

	if (!FindEntry(Table, Crew.Key))
	{
		throw std::runtime_error("The selected crew member no longer exists");
	}

	if (!Save.IsLegacyJson())
	{
		Detach(Save, Crew);
	}

	if (FromAccount)
	{
		std::erase_if(Table->Pairs, std::bind_front(IsCrewEntry, std::cref(Crew.Key)));
	}

	Save.SetDirty(true);
}

int64_t Barracks::Recruit(SaveGame& Save,
	Catalog const& Vehicles,
	CrewCatalog const& Names,
	RecruitCandidate const& Candidate,
	int Nation,
	int Class,
	uint32_t Cd,
	int Role)
{
	if (!Save.GetRoot() || Save.IsLegacyJson())
	{
		throw std::runtime_error("This save does not support independent barracks recruitment");
	}

	Vehicle const* Vehicle = Vehicles.ByCd(Cd);

	if (!Vehicle || !Vehicle->Enabled || !Vehicle->Listed || Vehicle->Conflict || !Vehicle->Id ||
		Vehicle->Id > 65535 || Vehicle->NationId != Nation || Class < 1 || Class > 5 ||
		Vehicle::ClassFromTags(Vehicle->Tags) != Class)
	{
		throw std::runtime_error("Select a valid nation, vehicle class and vehicle");
	}

	std::vector<int> Roles = Barracks::VehicleRoles(Vehicles, *Vehicle);

	if (std::find(Roles.begin(), Roles.end(), Role) == Roles.end())
	{
		throw std::runtime_error("This vehicle has no seat for the selected primary role");
	}

	RecruitVariant const* Chosen = nullptr;

	for (RecruitVariant const& Variant : Candidate.Variants)
	{
		if (Variant.Nation == Nation &&
			std::find(Variant.Roles.begin(), Variant.Roles.end(), Role) != Variant.Roles.end() &&
			(Variant.Vehicles.empty() ||
				std::find(Variant.Vehicles.begin(), Variant.Vehicles.end(), Vehicle->Name) !=
					Variant.Vehicles.end()))
		{
			Chosen = &Variant;
			break;
		}
	}

	if (!Chosen || !Names.GetBrotherhoodSkill())
	{
		throw std::runtime_error(
			"The selected recruitment violates native crew restrictions or lacks Brothers in Arms data");
	}

	if (!Candidate.Repeatable)
	{
		for (CrewSlot const& Member : CrewAssignments::Slots(Save))
		{
			for (RecruitVariant const& Variant : Candidate.Variants)
			{
				if (Member.Info.Nation == Variant.Nation && Member.Info.Passport == Variant.Passport)
				{
					throw std::runtime_error("This special crew member is already owned");
				}
			}
		}
	}

	Bytes Data = CrewDescriptor::Build(
		Nation, uint16_t(Vehicle->Id), Role, Chosen->Passport, Chosen->Female, Chosen->Premium);
	int SkillsOffset = 2 + ((Data[1] & 128) ? 2 : 1) + 3;
	Data.erase(Data.begin() + SkillsOffset, Data.begin() + SkillsOffset + 2);
	Data.insert(Data.begin() + SkillsOffset, {1, Names.GetBrotherhoodSkill(), 100, 1});
	Data[1] |= 16; // A fully trained, gifted (zero-XP) Brothers in Arms skill.
	ValuePtr Table = Save.GetRoot()->Get("tankmen");

	if (!Table)
	{
		Table = Value::Make(ValueKind::Dictionary);
		Save.GetRoot()->Set("tankmen", Table);
	}

	if (Table->Kind != ValueKind::Dictionary)
	{
		throw std::runtime_error("Invalid tankmen inventory");
	}

	ValuePtr Next = Save.GetRoot()->Get("nextTmanInvID");
	int64_t Id = Next ? std::max(int64_t(1), Next->AsInt(1)) : 1;

	for (const std::pair<std::shared_ptr<Value>, std::shared_ptr<Value>>& Pair : Table->Pairs)
	{
		int64_t Existing = Pair.first->AsInt(-1);

		if (Existing == INT64_MAX)
		{
			throw std::runtime_error("Crew inventory id limit reached");
		}

		Id = std::max(Id, Existing + 1);
	}

	if (Id == INT64_MAX)
	{
		throw std::runtime_error("Crew inventory id limit reached");
	}

	ValuePtr Record = Value::Make(ValueKind::Dictionary);
	Record->Set("compDescr", Value::FromBytes(Data));
	Record->Set("vehicle", Value::Number(0));
	Table->Set(Id, Record);
	Save.GetRoot()->Set("nextTmanInvID", Value::Number(Id + 1));
	Save.SetDirty(true);

	return Id;
}

void Barracks::SetExperience(SaveGame& Save, OwnedCrew const& Crew, uint32_t Experience)
{
	if (!Save.GetRoot())
	{
		throw std::runtime_error("Open an account save first");
	}

	if (Experience > 4000000000u)
	{
		throw std::runtime_error("Crew experience must be between 0 and 4000000000");
	}

	ValuePtr* Target = Descriptor(Save, Crew);

	if (!Target)
	{
		throw std::runtime_error("The selected crew member no longer exists");
	}

	Bytes Data = ReadDescriptor(*Target, Save.IsLegacyJson());
	CrewInfo Info = CrewDescriptor::Parse(Data, Save.IsLegacyJson());
	size_t Offset = Info.PassportOffset + (Save.IsLegacyJson() ? 8 : 6);

	if (Offset + 4 > Data.size())
	{
		throw std::runtime_error("Truncated crew experience");
	}

	for (size_t I = 0; I < 4; ++I)
	{
		Data[Offset + I] = uint8_t(Experience >> (8 * (Save.IsLegacyJson() ? I : 3 - I)));
	}

	if (Save.IsLegacyJson())
	{
		ValuePtr Encoded = Value::Make(ValueKind::Unicode);
		Encoded->Text = BinaryData::Base64(Data);
		*Target = Encoded;
	}
	else
	{
		*Target = Value::FromBytes(Data);
	}

	Save.SetDirty(true);
}

bool RecruitCandidate::Allows(int Nation, int Role) const
{
	for (RecruitVariant const& Variant : Variants)
	{
		if ((Nation < 0 || Variant.Nation == Nation) &&
			(!Role || std::find(Variant.Roles.begin(), Variant.Roles.end(), Role) != Variant.Roles.end()))
		{
			return true;
		}
	}

	return false;
}

bool RecruitCandidate::AllowsVehicle(Vehicle const& Vehicle) const
{
	for (RecruitVariant const& Variant : Variants)
	{
		if (Variant.Nation == Vehicle.NationId &&
			(Variant.Vehicles.empty() ||
				std::find(Variant.Vehicles.begin(), Variant.Vehicles.end(), Vehicle.Name) !=
					Variant.Vehicles.end()))
		{
			return true;
		}
	}

	return false;
}
