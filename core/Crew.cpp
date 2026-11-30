#include "Crew.h"
#include <regex>
#include <sstream>
#include <tuple>
#include <charconv>

static uint16_t Be16(Bytes const& D, size_t P)
{
	uint16_t N = BinaryData::U16(D, P);
	return uint16_t(N >> 8 | N << 8);
}

static uint32_t Be32(Bytes const& D, size_t P)
{
	uint32_t N = BinaryData::U32(D, P);
	return (N >> 24) | ((N >> 8) & 0xff00) | ((N << 8) & 0xff0000) | (N << 24);
}

static std::string CrewThemeKey(CrewGroup const& Group)
{
	if (!Group.Special)
	{
		return "ordinary";
	}

	std::string Key = TextUtils::Lower(Group.Key), Tags = TextUtils::Lower(Group.Tags);
	for (std::string_view Prefix : {"men_", "women_"})
	{
		if (Key.starts_with(Prefix))
		{
			Key.erase(0, Prefix.size());
		}

	}

	if (Key.find("twitch") != Key.npos)
	{
		return "twitch";
	}

	if (Key.starts_with("girls_und_panzer_"))
	{
		return "girls_und_panzer";
	}

	if (Tags.find("sabatoncrew") != Tags.npos)
	{
		return "sabaton";
	}

	if (Tags.find("offspringcrew") != Tags.npos)
	{
		return "offspring";
	}

	if (Key.starts_with("theboys_") || Key.starts_with("seven_"))
	{
		return "theboys";
	}

	static std::regex const Event(
		"^(ny[0-9]{2}(?:ruby)?|hw[0-9]{2}|bob[0-9]{2}|race[0-9]{2}|wt_(?:cn)?[0-9]{4}|wt[0-9]{2}|tc[0-9]{4}|"
		"birthday[0-9]+|onslaught_p[0-9]+|cosm[0-9]+|oow[0-9]+|boosteroid)(?:_|$).*"),
		Campaign(
			"^(?:tankmen_|commander_)?(bp(?:[0-9]+|h)|bp-commander-[0-9]+|pm[0-9]+|mtlb[0-9]+|auc)(?:_|$).*"),
		RoleSuffix("[_]?(?:commander|gunner|driver|radioman|loader)(?:[a-z0-9]*)(?:_[a-z]+)?$");
	std::smatch Match;
	if (std::regex_match(Key, Match, Event) || std::regex_match(Key, Match, Campaign))
	{
		return Match[1];
	}

	if (Key.starts_with("wt_"))
	{
		return "wt";
	}

	std::string Theme = std::regex_replace(Key, RoleSuffix, "");

	return Theme.empty() ? Key : Theme;
}

static std::vector<uint16_t> Ids(Section const* Section)
{
	std::vector<uint16_t> Out;
	if (!Section)
	{
		return Out;
	}

	for (size_t Pos = 0; Pos < Section->Value.size();)
	{
		unsigned long long Begin = Section->Value.find_first_of("0123456789", Pos);
		if (Begin == std::string::npos)
		{
			break;
		}

		unsigned long long End = Section->Value.find_first_not_of("0123456789", Begin);
		if (End == std::string::npos)
		{
			End = Section->Value.size();
		}

		unsigned Id{};
		std::from_chars_result Parsed =
			std::from_chars(Section->Value.data() + Begin, Section->Value.data() + End, Id);
		if (Parsed.ec == std::errc{} && Id <= 65535)
		{
			Out.push_back(uint16_t(Id));
		}

		Pos = End;
	}

	if (Out.empty())
	{
		for (::Section const& C : Section->Children)
		{
			std::string S = C.Name;
			unsigned long long N = S.find_first_of("0123456789");

			if (N != S.npos)
			{
				unsigned long Id = std::stoul(S.substr(N));
				if (Id <= 65535)
				{
					Out.push_back(uint16_t(Id));
				}

			}

		}

	}

	return Out;
}

static uint64_t PassportKey(CrewInfo const& Info)
{
	return uint64_t(Info.Nation) << 48 | uint64_t(Info.Passport.First) << 32 |
		   uint64_t(Info.Passport.Last) << 16 | Info.Passport.Icon;
}

static void PutBE16(Bytes& D, uint16_t V)
{
	D.push_back(uint8_t(V >> 8));
	D.push_back(uint8_t(V));
}

static void ReadCrewNames(Section const& Group, Catalog const& Catalog, int Ni, char const* Field,
						  std::unordered_map<uint32_t, std::string>& Target)
{
	if (Section const* Names = Group.Child(Field))
	{
		for (Section const& Name : Names->Children)
		{
			unsigned long long Begin = Name.Name.find_first_of("0123456789");
			if (Begin == Name.Name.npos)
			{
				continue;
			}

			unsigned long Id = std::stoul(Name.Name.substr(Begin));

			if (Id <= 65535)
			{
				std::string Text = Catalog.Localization(Name.Value);
				if (TextUtils::Lower(TextUtils::Trim(Text)) == "?empty?")
				{
					Text.clear();
				}

				Target[(uint32_t(Ni) << 16) | Id] = std::move(Text);
			}

		}

	}
}

static void Replace(CrewSlot const& S, Bytes const& D)
{
	if (S.Base64Encoded)
	{
		ValuePtr P = Value::Make(ValueKind::Unicode);
		P->Text = BinaryData::Base64(D);
		*S.Slot = P;
	}
	else
	{
		*S.Slot = Value::FromBytes(D);
	}
}

static void Set16(Bytes& D, size_t P, uint16_t V, bool Little)
{
	if (P + 2 > D.size())
	{
		throw std::runtime_error("Truncated crew passport");
	}

	D[P] = uint8_t(Little ? V : V >> 8);
	D[P + 1] = uint8_t(Little ? V >> 8 : V);
}

static ValuePtr* Slot(ValuePtr& P, std::string const& Key)
{
	if (!P || P->Kind != ValueKind::Dictionary)
	{
		return nullptr;
	}

	for (std::pair<ValuePtr, ValuePtr>& Pair : P->Pairs)
	{
		ValuePtr& EntryKey = Pair.first;
		ValuePtr& EntryValue = Pair.second;

		if ((EntryKey->Kind == ValueKind::Bytes || EntryKey->Kind == ValueKind::Unicode) &&
			EntryKey->Text == Key)
		{
			return &EntryValue;
		}

	}

	return nullptr;
}

Bytes CrewDescriptor::Build(int Nation, uint16_t Vehicle, int Role, Passport P, bool Female, bool Premium,
							bool Old)
{
	if (Nation < 0 || Nation > 15 || Role < 1 || Role > 5)
	{
		throw std::runtime_error("Invalid crew nationality or role");
	}

	uint8_t Flags = (Female ? 32 : 0) | (Premium ? 64 : 0);
	Bytes D;

	if (Old)
	{
		if (Vehicle > 255)
		{
			throw std::runtime_error("0.9.22 cannot represent extended vehicle ids");
		}

		D = {uint8_t((Nation << 4) | 8), uint8_t(Vehicle), uint8_t(Role), 100, 0, 0, Flags};
		BinaryData::Put16(D, P.First);
		BinaryData::Put16(D, P.Last);
		BinaryData::Put16(D, P.Icon);
		BinaryData::Put16(D, 1 | (50 << 5)); // Initial rank and skill levels per rank in the 9.x format.
		BinaryData::Put32(D, 0);

		return D;
	}

	if (Vehicle > 255)
	{
		Flags |= 128;
	}

	D = {uint8_t((Nation << 4) | 8), Flags};

	if (Flags & 128)
	{
		PutBE16(D, Vehicle);
	}
	else
	{
		D.push_back(uint8_t(Vehicle));
	}

	uint32_t Xp = 100000;
	D.push_back(uint8_t((Role << 1) | (Xp >> 16 & 1)));
	D.push_back(uint8_t(Xp >> 8));
	D.push_back(uint8_t(Xp));
	D.push_back(0);
	D.push_back(0);
	PutBE16(D, P.First);
	PutBE16(D, P.Last);
	PutBE16(D, P.Icon);
	BinaryData::Put32(D, 0);

	return D;
}

CrewInfo CrewDescriptor::Parse(Bytes const& D, bool Old)
{
	if (D.size() < 8)
	{
		throw std::runtime_error("Truncated crew descriptor");
	}

	CrewInfo R;
	R.Nation = D[0] >> 4;
	if ((D[0] & 15) != 8)
	{
		throw std::runtime_error("Not a tankman descriptor");
	}

	if (Old)
	{
		unsigned char Count = D[5];
		size_t Flag = 6ull + Count;
		if (Flag + 13 > D.size())
		{
			throw std::runtime_error("Truncated 0.9.22 crew descriptor");
		}

		unsigned char Flags = D[Flag];
		R.Vehicle = D[1];
		R.Role = D[2];
		R.EfficiencyXp = D[3];
		R.Female = (Flags & 32) != 0;
		R.Premium = (Flags & 64) != 0;
		R.PassportOffset = Flag + 1;
		R.Passport = {BinaryData::U16(D, Flag + 1), BinaryData::U16(D, Flag + 3),
					  BinaryData::U16(D, Flag + 5)};
		R.FreeXp = BinaryData::U32(D, Flag + 9);

		return R;
	}

	unsigned char Flags = D[1];
	size_t Pos = 2;

	if (Flags & 128)
	{
		R.Vehicle = Be16(D, Pos);
		Pos += 2;
	}
	else
	{
		R.Vehicle = D[Pos++];
	}

	if (Pos + 4 > D.size())
	{
		throw std::runtime_error("Truncated crew skills");
	}

	R.Role = D[Pos] >> 1;
	R.EfficiencyXp = (uint32_t(D[Pos] & 1) << 16) | (uint32_t(D[Pos + 1]) << 8) | D[Pos + 2];
	Pos += 3;
	unsigned char Skills = D[Pos++];
	if (Pos + size_t(Skills) + 1 > D.size())
	{
		throw std::runtime_error("Truncated crew skills");
	}

	R.Skills.assign(D.begin() + Pos, D.begin() + Pos + Skills);
	R.LastSkillLevel = D[Pos + Skills];
	Pos += Skills + 1;

	if (Flags & 16)
	{
		if (Pos >= D.size())
		{
			throw std::runtime_error("Truncated free crew skills");
		}

		R.FreeSkills = D[Pos++];
	}

	if (Flags & 8)
	{
		if (Pos >= D.size())
		{
			throw std::runtime_error("Truncated crew bonus skills");
		}

		Pos += size_t(D[Pos]) + 1;
	}

	if (Pos + 10 > D.size())
	{
		throw std::runtime_error("Truncated crew passport");
	}

	R.PassportOffset = Pos;
	R.Passport = {Be16(D, Pos), Be16(D, Pos + 2), Be16(D, Pos + 4)};
	R.FreeXp = Be32(D, Pos + 6);
	R.Female = (Flags & 32) != 0;
	R.Premium = (Flags & 64) != 0;

	return R;
}

Bytes CrewDescriptor::ChangePassport(Bytes const& Original, Passport Passport, bool Female, bool Premium,
									 bool Old)
{
	CrewInfo Info = CrewDescriptor::Parse(Original, Old);
	Bytes D = Original;
	size_t Flag = Old ? Info.PassportOffset - 1 : 1;
	D[Flag] = uint8_t((D[Flag] & ~96) | (Female ? 32 : 0) | (Premium ? 64 : 0));
	Set16(D, Info.PassportOffset, Passport.First, Old);
	Set16(D, Info.PassportOffset + 2, Passport.Last, Old);
	Set16(D, Info.PassportOffset + 4, Passport.Icon, Old);
	return D;
}

Bytes CrewDescriptor::ChangeVehicle(Bytes const& Original, uint16_t Vehicle, bool Old)
{
	CrewInfo Info = CrewDescriptor::Parse(Original, Old);
	Bytes D = Original;

	if (Old)
	{
		if (Vehicle > 255)
		{
			throw std::runtime_error("0.9.22 cannot represent extended vehicle ids");
		}

		D[1] = uint8_t(Vehicle);
		return D;
	}

	size_t OldWidth = (D[1] & 128) ? 2 : 1;
	D.erase(D.begin() + 2, D.begin() + 2 + OldWidth);
	Bytes Id;

	if (Vehicle > 255)
	{
		PutBE16(Id, Vehicle);
		D[1] |= 128;
	}
	else
	{
		Id.push_back(uint8_t(Vehicle));
		D[1] &= 127;
	}

	D.insert(D.begin() + 2, Id.begin(), Id.end());

	return D;
}

int CrewDescriptor::RoleId(std::string_view Name)
{
	static std::string_view const Roles[] = {"commander", "radioman", "driver", "gunner", "loader"};
	for (int Index = 0; Index < 5; ++Index)
	{
		if (Name == Roles[Index])
		{
			return Index + 1;
		}

	}

	return 0;
}

int CrewDescriptor::RoleOrder(int Role)
{
	static int const Order[] = {5, 0, 4, 2, 1, 3};
	return Role >= 1 && Role <= 5 ? Order[Role] : 5;
}

void CrewCatalog::Scan(Catalog const& Catalog)
{
	Groups.clear();
	PassportGroups.clear();
	IconGroups.clear();
	FirstNames.clear();
	LastNames.clear();
	BrotherhoodSkill = 0;

	if (Resource const* Source = Catalog.GetResources().Find("scripts/item_defs/tankmen/tankmen.xml"))
	{
		DataSection Document = DataSection::Parse(Source->Read());
		Section *Roles = Document.GetRoot().Child("roles"), *Skills = Document.GetRoot().Child("skills");

		if (Roles && Skills)
		{
			for (size_t Index = 0; Index < Skills->Children.size(); ++Index)
			{
				if (Skills->Children[Index].Name == "brotherhood" &&
					Roles->Children.size() + Index + 1 <= 255)
				{
					BrotherhoodSkill = uint8_t(Roles->Children.size() + Index + 1);
				}

			}

		}

	}

	static std::vector<std::string> const Nations = {"ussr",  "germany", "usa",	   "china",	 "france", "uk",
													 "japan", "czech",	 "sweden", "poland", "italy"};

	for (size_t Ni = 0; Ni < Nations.size(); ++Ni)
	{
		Resource const* R = Catalog.GetResources().Find("scripts/item_defs/tankmen/" + Nations[Ni] + ".xml");
		if (!R)
		{
			continue;
		}

		DataSection Doc = DataSection::Parse(R->Read());

		for (char const* const& Container : {"normalGroups", "premiumGroups"})
		{
			Section* Root = Doc.GetRoot().Child(Container);
			if (!Root)
			{
				continue;
			}

			for (Section const& Group : Root->Children)
			{
				std::vector<uint16_t> First = Ids(Group.Child("firstNames")),
									  Last = Ids(Group.Child("lastNames")), Icons = Ids(Group.Child("icons"));
				if (First.empty() || Last.empty() || Icons.empty())
				{
					continue;
				}

				CrewGroup Result;
				Result.Nation = Nations[Ni];
				Result.NationId = int(Ni);
				Result.Key = Group.Name;
				Result.Tags = Group.Text("tags");
				Result.Label = Catalog.Localization(Group.Text("userString", Group.Name));
				if (Result.Label.empty() || Result.Label.starts_with('#') ||
					TextUtils::Lower(TextUtils::Trim(Result.Label)) == "?empty?")
				{
					Result.Label = Group.Name;
				}

				std::string ThemeLabel =
					Catalog.Localization("#tooltips:notrecruitedtankman/" + Group.Name + "/label");
				if (!ThemeLabel.empty() && !ThemeLabel.starts_with('#') &&
					TextUtils::Lower(TextUtils::Trim(ThemeLabel)) != "?empty?")
				{
					Result.Label = std::move(ThemeLabel);
				}

				Result.Premium = std::string(Container) == "premiumGroups";
				Result.Female = TextUtils::Lower(Group.Text("sex")) == "female" ||
								TextUtils::Lower(Group.Name).starts_with("women");
				static std::regex const OrdinaryPattern("(?:men|women)[0-9]+");
				Result.Special = !std::regex_match(Group.Name, OrdinaryPattern);
				std::string RoleText = TextUtils::Trim(Group.Text("roles"));
				std::istringstream RoleInput(RoleText);
				std::string RoleName;
				while (RoleInput >> RoleName)
				{
					if (int Id = CrewDescriptor::RoleId(RoleName))
					{
						Result.AllowedRoles.push_back(Id);
					}

				}
				if (RoleText.empty())
				{
					Result.AllowedRoles = {1, 2, 3, 4, 5};
				}

				Result.Theme = CrewThemeKey(Result);
				Result.ThemeLabel =
					Result.Theme == TextUtils::Lower(Group.Name) ? Result.Label : Result.Theme;
				if (Result.Theme.starts_with("bp-commander-") && Result.Label != Group.Name)
				{
					Result.ThemeLabel = Result.Label;
				}

				std::replace(Result.ThemeLabel.begin(), Result.ThemeLabel.end(), '_', ' ');

				ReadCrewNames(Group, Catalog, Ni, "firstNames", FirstNames);
				ReadCrewNames(Group, Catalog, Ni, "lastNames", LastNames);
				static std::regex const VehicleTagPattern("[a-z]+:[A-Za-z0-9_]+");

				for (std::sregex_iterator Match(Result.Tags.begin(), Result.Tags.end(), VehicleTagPattern),
					 End;
					 Match != End; ++Match)
				{
					if (Vehicle const* Vehicle = Catalog.ByName(Match->str()))
					{
						if (Vehicle->NationId == int(Ni))
						{
							Result.BoundVehicles.push_back(Vehicle->Name);
						}

					}

				}

				for (Vehicle const& Vehicle : Catalog.GetVehicles())
				{
					if (Vehicle.NationId == int(Ni) && Vehicle.Enabled && !Vehicle.Conflict && Vehicle.Id)
					{
						Result.RecruitmentVehicle = uint16_t(Vehicle.Id);
						break;
					}

				}

				if (!Result.BoundVehicles.empty())
				{
					Result.RecruitmentVehicle = uint16_t(Catalog.ByName(Result.BoundVehicles.front())->Id);
					Result.Theme = "vehicle:" + Result.BoundVehicles.front();
					Result.ThemeLabel = Catalog.ByName(Result.BoundVehicles.front())->DisplayName;
				}

				unsigned long long Count = std::max({First.size(), Last.size(), Icons.size()});
				for (size_t N = 0; N < Count; ++N)
				{
					Result.Members.push_back(
						{First[N % First.size()], Last[N % Last.size()], Icons[N % Icons.size()]});
				}

				for (Passport const& Member : Result.Members)
				{
					decltype(FirstNames)::iterator Given =
						FirstNames.find((uint32_t(Ni) << 16) | Member.First);
					decltype(LastNames)::iterator Family = LastNames.find((uint32_t(Ni) << 16) | Member.Last);
					Result.MemberNames.push_back(
						TextUtils::Trim((Given == FirstNames.end() ? "" : Given->second) + " " +
										(Family == LastNames.end() ? "" : Family->second)));
					std::string IconName;

					if (Section const* IconTable = Group.Child("icons"))
					{
						for (Section const& Icon : IconTable->Children)
						{
							unsigned long long Digits = Icon.Name.find_first_of("0123456789");

							if (Digits != Icon.Name.npos &&
								std::stoul(Icon.Name.substr(Digits)) == Member.Icon)
							{
								IconName = TextUtils::Lower(Icon.Value);
								break;
							}

						}

					}

					int Role = 0;

					for (const std::pair<std::string, int>& Pair :
						 std::vector<std::pair<std::string, int>>{{"commander", 1},
																  {"gunner", 4},
																  {"driver", 3},
																  {"radioman", 2},
																  {"radio", 2},
																  {"operator", 2},
																  {"loader", 5}})
					{
						const std::string& Name = Pair.first;
						const int& Id = Pair.second;

						if (IconName.find(Name) != IconName.npos)
						{
							Role = Id;
							break;
						}

					}

					Result.MemberRoles.push_back(Role);
				}

				if (Result.Special && Result.Theme == TextUtils::Lower(Group.Name) &&
					!Result.MemberNames.empty() && !Result.MemberNames.front().empty() &&
					!Result.MemberNames.front().starts_with('#'))
				{
					Result.ThemeLabel = Result.MemberNames.front();
				}

				Groups.push_back(std::move(Result));
			}

		}

	}

	for (size_t Index = 0; Index < Groups.size(); ++Index)
	{
		for (Passport const& Member : Groups[Index].Members)
		{
			CrewInfo Info;
			Info.Nation = Groups[Index].NationId;
			Info.Passport = Member;
			uint64_t Key = PassportKey(Info);
			if (!PassportGroups.contains(Key) || Groups[Index].Special)
			{
				PassportGroups[Key] = Index;
			}

			std::vector<size_t>& ByIcon = IconGroups[(uint32_t(Info.Nation) << 16) | Member.Icon];
			if (std::find(ByIcon.begin(), ByIcon.end(), Index) == ByIcon.end())
			{
				ByIcon.push_back(Index);
			}

		}

	}
}

CrewGroup const* CrewCatalog::GroupFor(CrewInfo const& Info) const
{
	if (decltype(PassportGroups)::const_iterator Found = PassportGroups.find(PassportKey(Info));
		Found != PassportGroups.end())
	{
		return &Groups[Found->second];
	}

	decltype(IconGroups)::const_iterator Found =
		IconGroups.find((uint32_t(Info.Nation) << 16) | Info.Passport.Icon);

	if (Found != IconGroups.end())
	{
		for (unsigned long long Index : Found->second)
		{
			CrewGroup const& Group = Groups[Index];
			bool First = false, Last = false;

			for (Passport const& Member : Group.Members)
			{
				First |= Member.First == Info.Passport.First;
				Last |= Member.Last == Info.Passport.Last;
			}

			if (First && Last)
			{
				return &Group;
			}

		}

	}

	return nullptr;
}

bool CrewCatalog::IsSpecial(CrewInfo const& I) const
{
	CrewGroup const* Group = GroupFor(I);
	return Group && Group->Special;
}

std::string CrewCatalog::NameFor(CrewInfo const& Info) const
{
	decltype(FirstNames)::const_iterator First =
		FirstNames.find((uint32_t(Info.Nation) << 16) | Info.Passport.First);
	decltype(LastNames)::const_iterator Last =
		LastNames.find((uint32_t(Info.Nation) << 16) | Info.Passport.Last);
	return TextUtils::Trim((First == FirstNames.end() ? "" : First->second) + " " +
						   (Last == LastNames.end() ? "" : Last->second));
}

CrewGroup const* CrewCatalog::Ordinary(int Nation, bool Female) const
{
	char const* Name = Female ? "women1" : "men1";
	for (CrewGroup const& G : Groups)
	{
		if (G.NationId == Nation && G.Key == Name)
		{
			return &G;
		}

	}

	return nullptr;
}

std::vector<CrewSlot> CrewAssignments::Slots(SaveGame& Save, std::set<int64_t> const& Selected)
{
	std::vector<CrewSlot> Out;
	if (!Save.GetRoot())
	{
		return Out;
	}

	if (Save.IsLegacyJson())
	{
		for (std::pair<ValuePtr, ValuePtr>& Pair : Save.GetRoot()->Get("vehicles")->Pairs)
		{
			ValuePtr& VehicleKey = Pair.first;
			ValuePtr& VehicleRecord = Pair.second;

			int64_t Vid;

			try
			{
				Vid = std::stoll(VehicleKey->Text);
			}
			catch (...)
			{
				continue;
			}

			if (!Selected.empty() && !Selected.contains(Vid))
			{
				continue;
			}

			ValuePtr Crew = VehicleRecord->Get("crew");
			if (!Crew)
			{
				continue;
			}

			for (std::pair<ValuePtr, ValuePtr>& Pair : Crew->Pairs)
			{
				ValuePtr& EntryValue = Pair.second;

				try
				{
					Bytes Bytes = BinaryData::Unbase64(EntryValue->Text);
					Out.push_back({0, Vid, &EntryValue, true, Bytes, CrewDescriptor::Parse(Bytes, true)});
				}
				catch (...)
				{
				}
			}

		}

	}
	else
	{
		std::map<int64_t, int64_t> Owners;

		for (const std::pair<ValuePtr, ValuePtr>& Pair : Save.GetRoot()->Get("vehicles")->Pairs)
		{
			const ValuePtr& EntryKey = Pair.first;
			const ValuePtr& EntryValue = Pair.second;

			ValuePtr Crew = EntryValue->Get("crew");
			if (!Crew)
			{
				continue;
			}

			for (const std::shared_ptr<Value>& Member : Crew->Items)
			{
				if (Member->Kind != ValueKind::None)
				{
					Owners[Member->AsInt(-1)] = EntryKey->AsInt();
				}

			}

		}

		ValuePtr Tankmen = Save.GetRoot()->Get("tankmen");
		if (!Tankmen)
		{
			return Out;
		}

		for (std::pair<ValuePtr, ValuePtr>& Pair : Tankmen->Pairs)
		{
			ValuePtr& EntryKey = Pair.first;
			ValuePtr& EntryValue = Pair.second;

			int64_t Id = EntryKey->AsInt(-1), Vid = Owners.contains(Id) ? Owners[Id] : 0;
			if (!Selected.empty() && !Selected.contains(Vid))
			{
				continue;
			}

			ValuePtr* Target = &EntryValue;
			if (EntryValue->Kind == ValueKind::Dictionary)
			{
				Target = Slot(EntryValue, "compDescr");
			}

			if (!Target || !*Target || (*Target)->Kind != ValueKind::Bytes)
			{
				continue;
			}

			try
			{
				std::string& Text = (*Target)->Text;
				Bytes Bytes(Text.begin(), Text.end());
				Out.push_back({Id, Vid, Target, false, Bytes, CrewDescriptor::Parse(Bytes)});
			}
			catch (...)
			{
			}
		}

	}

	return Out;
}

size_t CrewAssignments::AssignGroup(SaveGame& Save, CrewCatalog const& C, std::vector<size_t> const& Groups,
									std::set<int64_t> const& Selected, bool Preview)
{
	if (!Save.GetRoot())
	{
		throw std::runtime_error("Open an account save first");
	}

	if (Groups.empty())
	{
		throw std::runtime_error("Select one or more crew groups");
	}

	size_t Changed = 0;
	std::vector<CrewSlot> Slots = CrewAssignments::Slots(Save, Selected);
	std::map<std::pair<int64_t, int>, std::vector<CrewSlot const*>> Mounted;
	for (CrewSlot const& Slot : Slots)
	{
		if (Slot.VehicleId)
		{
			Mounted[{Slot.VehicleId, Slot.Info.Nation}].push_back(&Slot);
		}

	}

	struct Candidate
	{
		CrewGroup const* Group;
		size_t Member;
		int Role;
	};

	// Reserve role-specific portraits across the entire combined theme before
	// filling unmatched seats. Free barracks crew are deliberately excluded.
	for (const std::pair<const std::pair<long long, int>, std::vector<CrewSlot const*>>& Pair : Mounted)
	{
		const std::pair<long long, int>& Owner = Pair.first;
		const std::vector<CrewSlot const*>& Members = Pair.second;

		std::vector<Candidate> Candidates;

		for (unsigned long long Index : Groups)
		{
			CrewGroup const& Group = C.GetGroups().at(Index);
			if (Group.NationId != Owner.second)
			{
				continue;
			}

			for (size_t Member = 0; Member < Group.Members.size(); ++Member)
			{
				Candidates.push_back(
					{&Group, Member, Member < Group.MemberRoles.size() ? Group.MemberRoles[Member] : 0});
			}

		}

		if (Candidates.empty())
		{
			continue;
		}

		std::vector<size_t> Assignments(Members.size(), SIZE_MAX);
		std::vector<bool> Used(Candidates.size());

		for (size_t Seat = 0; Seat < Members.size(); ++Seat)
		{
			for (size_t Index = 0; Index < Candidates.size(); ++Index)
			{
				if (!Used[Index] && Candidates[Index].Role &&
					Candidates[Index].Role == Members[Seat]->Info.Role)
				{
					Assignments[Seat] = Index;
					Used[Index] = true;
					break;
				}

			}

		}

		size_t Repeat = 0;

		for (size_t Seat = 0; Seat < Members.size(); ++Seat)
		{
			if (Assignments[Seat] == SIZE_MAX)
			{
				decltype(Used)::iterator Free = std::find(Used.begin(), Used.end(), false);
				Assignments[Seat] =
					Free == Used.end() ? Repeat++ % Candidates.size() : size_t(Free - Used.begin());
				Used[Assignments[Seat]] = true;
			}

			Candidate const& Choice = Candidates[Assignments[Seat]];
			CrewSlot const& Slot = *Members[Seat];
			Bytes Descriptor = CrewDescriptor::ChangePassport(
				Slot.Descriptor, Choice.Group->Members[Choice.Member], Choice.Group->Female,
				Choice.Group->Premium, Save.IsLegacyJson());

			if (Descriptor != Slot.Descriptor)
			{
				++Changed;
				if (!Preview)
				{
					Replace(Slot, Descriptor);
				}

			}

		}

	}

	if (Changed && !Preview)
	{
		Save.SetDirty(true);
	}

	return Changed;
}

size_t CrewAssignments::RecruitGroup(SaveGame& Save, CrewGroup const& Group, size_t Count)
{
	if (Save.IsLegacyJson())
	{
		throw std::runtime_error(
			"0.9.22 stores crew within vehicle records and has no independent barracks inventory");
	}

	if (!Save.GetRoot() || Group.Members.empty() || !Group.RecruitmentVehicle || Count > 1000)
	{
		throw std::runtime_error("Invalid crew recruitment request");
	}

	ValuePtr Table = Save.GetRoot()->Get("tankmen");

	if (!Table)
	{
		Table = Value::Make(ValueKind::Dictionary);
		Save.GetRoot()->Set("tankmen", Table);
	}

	ValuePtr Next = Save.GetRoot()->Get("nextTmanInvID");
	int64_t Id = Next ? Next->AsInt(1) : 1;
	for (const std::pair<std::shared_ptr<Value>, std::shared_ptr<Value>>& Pair : Table->Pairs)
	{
		Id = std::max(Id, Pair.first->AsInt() + 1);
	}

	std::set<std::tuple<int, uint16_t, uint16_t, uint16_t>> Existing;
	for (CrewSlot const& Member : CrewAssignments::Slots(Save))
	{
		Existing.emplace(Member.Info.Nation, Member.Info.Passport.First, Member.Info.Passport.Last,
						 Member.Info.Passport.Icon);
	}

	size_t Added = 0;

	for (size_t I = 0; I < Count; ++I)
	{
		Passport const& Passport = Group.Members[I % Group.Members.size()];
		if (!Existing.emplace(Group.NationId, Passport.First, Passport.Last, Passport.Icon).second)
		{
			continue;
		}

		ValuePtr Record = Value::Make(ValueKind::Dictionary);
		int Role = I % Group.Members.size() < Group.MemberRoles.size()
					   ? Group.MemberRoles[I % Group.Members.size()]
					   : 0;
		Record->Set("compDescr", Value::FromBytes(CrewDescriptor::Build(
									 Group.NationId, Group.RecruitmentVehicle, Role ? Role : 1, Passport,
									 Group.Female, Group.Premium)));
		Record->Set("vehicle", Value::Number(0));
		Table->Set(Id++, Record);
		++Added;
	}

	Save.GetRoot()->Set("nextTmanInvID", Value::Number(Id));
	Save.SetDirty(Save.IsDirty() || Added != 0);

	return Added;
}
