#include "Geometry.h"
#include <bit>
#include <cstring>
#include <sstream>
#include <tuple>

static std::string FixedString(Bytes const& Data, size_t Offset, size_t Length)
{
	if (Offset > Data.size() || Length > Data.size() - Offset)
	{
		throw std::runtime_error("Truncated mesh string");
	}

	size_t End = Offset;
	while (End < Offset + Length && Data[End])
	{
		++End;
	}
	return std::string(Data.begin() + Offset, Data.begin() + End);
}

static bool IsCloserArmorHit(ArmorHit const& Left, ArmorHit const& Right)
{
	return Left.Distance < Right.Distance;
}

static bool IsDuplicateArmorHit(ArmorHit const& Left, ArmorHit const& Right)
{
	return Left.Material == Right.Material && std::abs(Left.Distance - Right.Distance) < 1e-4f;
}

static std::string ModelPath(Section const& Component, bool Collision)
{
	if (Collision)
	{
		if (Section const* HitTester = Component.Child("hitTester"))
		{
			std::string Path = HitTester->Text("collisionModelClient");
			if (Path.empty())
			{
				Path = HitTester->Text("collisionModelServer");
			}

			if (TextUtils::Lower(Path).ends_with(".model"))
			{
				Path.resize(Path.size() - 6);
			}

			return Path + ".havok";
		}

	}

	if (Section const* Models = Component.Child("models"))
	{
		return Models->Text("undamaged");
	}

	return {};
}

static Matrix4 NodeTransform(Section const& Node)
{
	Matrix4 Result;
	Section const* Transform = Node.Child("transform");
	if (!Transform)
	{
		return Result;
	}

	std::istringstream Input(Transform->Value);
	bool Parsed = true;

	for (size_t Row = 0; Row < 4; ++Row)
	{
		for (size_t Column = 0; Column < 3; ++Column)
		{
			if (!(Input >> Result.Values[Row * 4 + Column]))
			{
				Parsed = false;
			}

		}

	}

	if (!Parsed && !Transform->Children.empty())
	{
		Result = {};

		for (size_t Row = 0; Row < 4; ++Row)
		{
			Vector3 Value =
				Vector3::Parse(Transform->Text("row" + std::to_string(Row), Row == 0   ? "1 0 0"
																			: Row == 1 ? "0 1 0"
																			: Row == 2 ? "0 0 1"
																					   : "0 0 0"));
			Result.Values[Row * 4] = Value.X;
			Result.Values[Row * 4 + 1] = Value.Y;
			Result.Values[Row * 4 + 2] = Value.Z;
		}

	}

	return Result;
}

static void CollectNodes(Section const& Node, Matrix4 Parent, std::map<std::string, Matrix4>& Result)
{
	Matrix4 World = NodeTransform(Node) * Parent;
	Result[Node.Text("identifier")] = World;
	for (Section const& Child : Node.Children)
	{
		if (Child.Name == "node")
		{
			CollectNodes(Child, World, Result);
		}

	}
}

static std::map<std::string, Bytes> PrimitiveSections(Bytes const& Data)
{
	if (Data.size() < 8)
	{
		throw std::runtime_error("Truncated primitive resource");
	}

	uint32_t TableSize = BinaryData::U32(Data, Data.size() - 4);
	if (TableSize > Data.size() - 8)
	{
		throw std::runtime_error("Invalid primitive section table");
	}

	size_t TableStart = Data.size() - 4 - TableSize;
	size_t Position = TableStart, Payload = 4;
	std::map<std::string, Bytes> Result;

	while (Position + 24 <= Data.size() - 4)
	{
		uint32_t Size = BinaryData::U32(Data, Position), NameSize = BinaryData::U32(Data, Position + 20);
		Position += 24;
		if (!NameSize || NameSize > Data.size() - 4 - Position || Size > TableStart - Payload)
		{
			throw std::runtime_error("Primitive section exceeds its container");
		}

		std::string Name = FixedString(Data, Position, NameSize);
		Result.emplace(Name, Bytes(Data.begin() + Payload, Data.begin() + Payload + Size));
		Position += (size_t(NameSize) + 3) & ~size_t(3);
		Payload += (size_t(Size) + 3) & ~size_t(3);
	}

	return Result;
}

static Mesh ReadModelPart(Catalog const& Catalog, AssemblySelection const& Selection, Section const& Part,
						  std::string const& Component)
{
	std::string Path = ModelPath(Part, Selection.Collision);
	Mesh Geometry;

	if (Selection.Collision)
	{
		Resource const* Source = Catalog.GetResources().Find(Path);

		if (Source)
		{
			try
			{
				Geometry = MeshCodec::ReadHavok(Source->Read(), Component);
			}
			catch (std::exception const& Error)
			{
				throw std::runtime_error(Component + ": " + Error.what());
			}
		}
		else
		{
			std::string LegacyPath =
				Path.ends_with(".havok") ? Path.substr(0, Path.size() - 6) + ".model" : Path;
			if (!Catalog.GetResources().Find(LegacyPath))
			{
				throw std::runtime_error("Collision resource not found: " + Path);
			}

			Geometry = MeshCodec::ReadVisual(Catalog.GetResources(), LegacyPath, Component);
		}

	}
	else
	{
		Geometry = MeshCodec::ReadVisual(Catalog.GetResources(), Path, Component);
	}

	if (Section const* Armor = Part.Child("armor"))
	{
		for (MeshMaterial& Material : Geometry.Materials)
		{
			for (Section const& Zone : Armor->Children)
			{
				if (TextUtils::Lower(Zone.Name) == TextUtils::Lower(Material.Zone))
				{
					Material.Zone = Zone.Name;
					Material.Thickness = std::stof(Zone.Value);
					break;
				}

			}

		}

	}

	return Geometry;
}

static Section const& SelectModule(Section const* Group, std::string const& Name)
{
	if (!Group || Group->Children.empty())
	{
		throw std::runtime_error("Missing model module group");
	}

	if (!Name.empty())
	{
		if (Section const* Result = Group->Child(Name))
		{
			return *Result;
		}

		throw std::runtime_error("Selected module is absent: " + Name);
	}

	return Group->Children.front();
}

static Resource const& Variant(ResourceIndex const& Resources, std::string Base,
							   std::initializer_list<char const*> Suffixes)
{
	for (char const* Suffix :
		 {".model", ".visual_processed", ".visual", ".primitives_processed", ".primitives"})
	{
		if (TextUtils::Lower(Base).ends_with(Suffix))
		{
			Base.resize(Base.size() - std::strlen(Suffix));
			break;
		}

	}

	for (char const* Suffix : Suffixes)
	{
		if (Resource const* Found = Resources.Find(Base + Suffix))
		{
			return *Found;
		}

	}

	throw std::runtime_error("Model resource not found: " + Base);
}

static void WriteSdkFloat(Bytes& Result, float Value)
{
	BinaryData::Put32(Result, std::bit_cast<uint32_t>(Value));
}

Matrix4 Matrix4::Translation(Vector3 Offset)
{
	Matrix4 Result;
	Result.Values[12] = Offset.X;
	Result.Values[13] = Offset.Y;
	Result.Values[14] = Offset.Z;
	return Result;
}

Matrix4 Matrix4::operator*(Matrix4 const& Right) const
{
	Matrix4 Result;
	Result.Values.fill(0);

	for (size_t Row = 0; Row < 4; ++Row)
	{
		for (size_t Column = 0; Column < 4; ++Column)
		{
			for (size_t Inner = 0; Inner < 4; ++Inner)
			{
				Result.Values[Row * 4 + Column] += Values[Row * 4 + Inner] * Right.Values[Inner * 4 + Column];
			}

		}

	}

	return Result;
}

Vector3 Matrix4::TransformPoint(Vector3 Point) const
{
	return {Point.X * Values[0] + Point.Y * Values[4] + Point.Z * Values[8] + Values[12],
			Point.X * Values[1] + Point.Y * Values[5] + Point.Z * Values[9] + Values[13],
			Point.X * Values[2] + Point.Y * Values[6] + Point.Z * Values[10] + Values[14]};
}

Vector3 Vector3::Parse(std::string const& Value)
{
	std::istringstream Input(Value);
	Vector3 Result;
	if (!(Input >> Result.X >> Result.Y >> Result.Z))
	{
		throw std::runtime_error("Expected a 3D vector");
	}

	return Result;
}

void Mesh::ComputeBounds()
{
	if (Triangles.empty())
	{
		Minimum = Maximum = {};
		return;
	}

	Minimum = Maximum = Triangles[0].Positions[0];

	for (MeshTriangle const& Triangle : Triangles)
	{
		for (Vector3 Point : Triangle.Positions)
		{
			Minimum = {std::min(Minimum.X, Point.X), std::min(Minimum.Y, Point.Y),
					   std::min(Minimum.Z, Point.Z)};
			Maximum = {std::max(Maximum.X, Point.X), std::max(Maximum.Y, Point.Y),
					   std::max(Maximum.Z, Point.Z)};
		}

	}
}

void Mesh::Merge(Mesh Other)
{
	uint32_t Offset = uint32_t(Materials.size());
	Materials.insert(Materials.end(), Other.Materials.begin(), Other.Materials.end());

	for (MeshTriangle& Triangle : Other.Triangles)
	{
		Triangle.Material += Offset;
		Triangles.push_back(std::move(Triangle));
	}

	Diagnostics.insert(Diagnostics.end(), Other.Diagnostics.begin(), Other.Diagnostics.end());
	ComputeBounds();
}

void Mesh::Transform(Matrix4 const& Matrix)
{
	for (MeshTriangle& Triangle : Triangles)
	{
		for (Vector3& Point : Triangle.Positions)
		{
			Point = Matrix.TransformPoint(Point);
		}

	}

	ComputeBounds();
}

void VehicleModel::ApplyArmorThickness(Mesh& Geometry, DataSection const& Definition,
									   AssemblySelection const& Selection)
{
	Section const& Chassis = SelectModule(Definition.GetRoot().Child("chassis"), Selection.Chassis);
	Section const& Turret = SelectModule(
		Definition.GetRoot().Child("turrets" + std::to_string(Selection.TurretSlot)), Selection.Turret);
	Section const& Gun = SelectModule(Turret.Child("guns"), Selection.Gun);

	for (MeshMaterial& Material : Geometry.Materials)
	{
		Material.Thickness = 0;
		Section const* Part = Material.Component == "Hull"		? Definition.GetRoot().Child("hull")
							  : Material.Component == "Chassis" ? &Chassis
							  : Material.Component == "Turret"	? &Turret
							  : Material.Component == "Gun"		? &Gun
																: nullptr;
		Section const* Armor = Part ? Part->Child("armor") : nullptr;
		if (!Armor)
		{
			continue;
		}

		for (Section const& Zone : Armor->Children)
		{
			if (TextUtils::Lower(Zone.Name) == TextUtils::Lower(Material.Zone))
			{
				Material.Zone = Zone.Name;
				Material.Thickness = std::stof(Zone.Value);
				break;
			}

		}

	}
}

Mesh VehicleModel::Build(Catalog const& Catalog, Vehicle const&, DataSection const& Definition,
						 AssemblySelection const& Selection)
{
	Section const& Root = Definition.GetRoot();
	Section const* Hull = Root.Child("hull");
	if (!Hull)
	{
		throw std::runtime_error("Vehicle has no hull");
	}

	Section const& Chassis = SelectModule(Root.Child("chassis"), Selection.Chassis);
	Section const& Turret =
		SelectModule(Root.Child("turrets" + std::to_string(Selection.TurretSlot)), Selection.Turret);
	Section const& Gun = SelectModule(Turret.Child("guns"), Selection.Gun);

	Mesh HullMesh = ReadModelPart(Catalog, Selection, *Hull, "Hull");
	Mesh ChassisMesh = ReadModelPart(Catalog, Selection, Chassis, "Chassis");
	Mesh TurretMesh = ReadModelPart(Catalog, Selection, Turret, "Turret");
	Mesh GunMesh = ReadModelPart(Catalog, Selection, Gun, "Gun");
	Matrix4 TurretTransform;

	if (decltype(HullMesh.Nodes)::iterator Joint = HullMesh.Nodes.find("HP_turretJoint");
		Joint != HullMesh.Nodes.end())
	{
		TurretTransform = Joint->second;
	}
	else if (Section const* Positions = Hull->Child("turretPositions");
			 Positions && size_t(Selection.TurretSlot) < Positions->Children.size())
	{
		TurretTransform =
			Matrix4::Translation(Vector3::Parse(Positions->Children[Selection.TurretSlot].Value));
	}

	Matrix4 GunTransform;

	if (decltype(TurretMesh.Nodes)::iterator Joint = TurretMesh.Nodes.find("HP_gunJoint");
		Joint != TurretMesh.Nodes.end())
	{
		GunTransform = Joint->second;
	}
	else if (Section const* Position = Turret.Child("gunPosition"))
	{
		GunTransform = Matrix4::Translation(Vector3::Parse(Position->Value));
	}

	if (decltype(ChassisMesh.Nodes)::iterator Anchor = ChassisMesh.Nodes.find("V");
		Anchor != ChassisMesh.Nodes.end())
	{
		ChassisMesh.Transform(Matrix4::Translation(
			{-Anchor->second.Values[12], -Anchor->second.Values[13], -Anchor->second.Values[14]}));
	}
	else if (Section const* Position = Chassis.Child("hullPosition"))
	{
		ChassisMesh.Transform(Matrix4::Translation(Vector3::Parse(Position->Value) * -1));
	}

	GunMesh.Transform(GunTransform * TurretTransform);
	TurretMesh.Transform(TurretTransform);
	HullMesh.Merge(std::move(ChassisMesh));
	HullMesh.Merge(std::move(TurretMesh));
	HullMesh.Merge(std::move(GunMesh));

	return HullMesh;
}

std::vector<ArmorHit> VehicleModel::IntersectArmor(Mesh const& Geometry, Vector3 Origin, Vector3 Direction,
												   float Normalization)
{
	Direction = Vector3::Normalized(Direction);
	std::vector<ArmorHit> Result;

	for (size_t Index = 0; Index < Geometry.Triangles.size(); ++Index)
	{
		MeshTriangle const& Triangle = Geometry.Triangles[Index];
		Vector3 Edge1 = Triangle.Positions[1] - Triangle.Positions[0];
		Vector3 Edge2 = Triangle.Positions[2] - Triangle.Positions[0];
		Vector3 Perpendicular = Vector3::Cross(Direction, Edge2);
		float Determinant = Vector3::Dot(Edge1, Perpendicular);
		if (std::abs(Determinant) < 1e-9f)
		{
			continue;
		}

		Vector3 Relative = Origin - Triangle.Positions[0];
		float U = Vector3::Dot(Relative, Perpendicular) / Determinant;
		if (U < 0 || U > 1)
		{
			continue;
		}

		Vector3 Q = Vector3::Cross(Relative, Edge1);
		float V = Vector3::Dot(Direction, Q) / Determinant;
		if (V < 0 || U + V > 1)
		{
			continue;
		}

		float Distance = Vector3::Dot(Edge2, Q) / Determinant;
		if (Distance <= 1e-5f)
		{
			continue;
		}

		float Cosine = std::clamp(
			std::abs(Vector3::Dot(Vector3::Normalized(Vector3::Cross(Edge1, Edge2)), Direction)), 0.f, 1.f);
		float Angle = std::acos(Cosine) * 180.f / 3.14159265358979323846f;
		float AdjustedCosine =
			std::cos(std::max(0.f, Angle - Normalization) * 3.14159265358979323846f / 180.f);
		float Nominal = Geometry.Materials.at(Triangle.Material).Thickness;
		Result.push_back(
			{Index, Triangle.Material, Distance, Angle,
			 AdjustedCosine > 1e-6f ? Nominal / AdjustedCosine : std::numeric_limits<float>::infinity(),
			 Origin + Direction * Distance});
	}

	std::sort(Result.begin(), Result.end(), IsCloserArmorHit);
	// A ray through the common edge of two triangles hits one physical surface.
	Result.erase(std::unique(Result.begin(), Result.end(), IsDuplicateArmorHit), Result.end());

	return Result;
}

Mesh MeshCodec::ReadSdk(Bytes const& Data)
{
	if (FixedString(Data, 0, 8) != "WVSMESH2" || BinaryData::U16(Data, 8) != 2)
	{
		throw std::runtime_error("Unsupported SDK mesh cache");
	}

	uint16_t Flags = BinaryData::U16(Data, 10);
	uint32_t ZoneCount = BinaryData::U32(Data, 12), TextureCount = BinaryData::U32(Data, 16),
			 TriangleCount = BinaryData::U32(Data, 20);
	if (ZoneCount > 100000 || TextureCount > 100000 || TriangleCount > 3000000)
	{
		throw std::runtime_error("SDK mesh exceeds limits");
	}

	size_t Position = 24 + ((Flags & 1) ? 24 : 0);
	if (Flags & ~1u || Position > Data.size())
	{
		throw std::runtime_error("Invalid SDK mesh flags or bounds");
	}

	std::vector<std::string> Zones, Textures;

	for (std::vector<std::string>* Table : {&Zones, &Textures})
	{
		for (uint32_t Index = 0, Count = Table == &Zones ? ZoneCount : TextureCount; Index < Count; ++Index)
		{
			uint16_t Length = BinaryData::U16(Data, Position);
			Position += 2;
			Table->push_back(FixedString(Data, Position, Length));
			Position += Length;
		}

	}

	if (uint64_t(TriangleCount) * 69 > Data.size() - Position)
	{
		throw std::runtime_error("Truncated SDK triangles");
	}

	Mesh Result;
	std::map<std::pair<int, int>, uint32_t> Materials;

	for (uint32_t Index = 0; Index < TriangleCount; ++Index, Position += 69)
	{
		int Zone = int32_t(BinaryData::U32(Data, Position + 60)),
			Texture = int32_t(BinaryData::U32(Data, Position + 64));
		std::pair<int, int> Key = std::pair(Zone, Texture);

		if (!Materials.contains(Key))
		{
			Materials[Key] = uint32_t(Result.Materials.size());
			std::string ZoneName = Zone >= 0 && size_t(Zone) < Zones.size() ? Zones[Zone] : "";
			std::string Component = "SDK";
			unsigned long long Separator = ZoneName.find('/');

			if (Separator != ZoneName.npos)
			{
				std::string Prefix = ZoneName.substr(0, Separator);

				if (Prefix == "Hull" || Prefix == "Chassis" || Prefix == "Turret" || Prefix == "Gun")
				{
					Component = std::move(Prefix);
					ZoneName.erase(0, Separator + 1);
				}

			}

			Result.Materials.push_back(
				{std::move(Component), std::move(ZoneName),
				 Texture >= 0 && size_t(Texture) < Textures.size() ? Textures[Texture] : "", 0});
		}

		MeshTriangle Triangle;
		Triangle.Material = Materials.at(Key);
		Triangle.HasTextureCoordinates = Data.at(Position + 68) != 0;

		for (size_t Corner = 0; Corner < 3; ++Corner)
		{
			size_t Offset = Position + Corner * 12;
			Triangle.Positions[Corner] = {BinaryData::Float32(Data, Offset),
										  BinaryData::Float32(Data, Offset + 4),
										  BinaryData::Float32(Data, Offset + 8)};
			Triangle.TexCoords[Corner] = {BinaryData::Float32(Data, Position + 36 + Corner * 8),
										  BinaryData::Float32(Data, Position + 40 + Corner * 8)};
		}

		Result.Triangles.push_back(Triangle);
	}

	Result.ComputeBounds();

	return Result;
}

Mesh MeshCodec::ReadVisual(ResourceIndex const& Resources, std::string const& ModelPath,
						   std::string Component)
{
	Resource const* Source = Resources.Find(ModelPath);
	if (!Source)
	{
		throw std::runtime_error("Model not found: " + ModelPath);
	}

	DataSection Model = DataSection::Parse(Source->Read());
	std::string VisualBase;

	for (char const* Name : {"nodefullVisual", "nodelessVisual", "visual", "billboardVisual"})
	{
		if (Section* Node = Model.GetRoot().Child(Name))
		{
			VisualBase = Node->Value;
			break;
		}

	}

	if (VisualBase.empty())
	{
		VisualBase = ModelPath;
	}

	DataSection Visual =
		DataSection::Parse(Variant(Resources, VisualBase, {".visual_processed", ".visual"}).Read());
	std::map<std::string, Bytes> Primitives =
		PrimitiveSections(Variant(Resources, VisualBase, {".primitives_processed", ".primitives"}).Read());
	Mesh Result;
	for (Section const& Node : Visual.GetRoot().Children)
	{
		if (Node.Name == "node")
		{
			CollectNodes(Node, {}, Result.Nodes);
		}

	}

	struct Vertex
	{
		Vector3 Position;
		Vector2 Uv;
	};

	static std::map<std::string, size_t> const Strides = {
		{"xyznuv", 24},		   {"xyznuvtb", 32},		{"xyznuviiiwwtb", 37},
		{"set3/xyznuvpc", 24}, {"set3/xyznuvtbpc", 32}, {"set3/xyznuviiiwwtbpc", 40}};

	for (Section const& RenderSet : Visual.GetRoot().Children)
	{
		if (RenderSet.Name != "renderSet")
		{
			continue;
		}

		std::vector<std::string> Palette;
		for (Section const& Child : RenderSet.Children)
		{
			if (Child.Name == "node")
			{
				Palette.push_back(Child.Value);
			}

		}

		for (Section const& Geometry : RenderSet.Children)
		{
			if (Geometry.Name != "geometry")
			{
				continue;
			}

			Bytes const& VertexData = Primitives.at(Geometry.Text("vertices"));
			std::string Format = FixedString(VertexData, 0, 64);
			size_t VertexStart = 68;
			uint32_t VertexCount = BinaryData::U32(VertexData, 64);

			if (Format.find("BPVT") != Format.npos)
			{
				Format = FixedString(VertexData, 68, 64);
				VertexCount = BinaryData::U32(VertexData, 132);
				VertexStart = 136;
			}

			decltype(Strides)::const_iterator FoundStride = Strides.find(Format);
			if (FoundStride == Strides.end())
			{
				throw std::runtime_error("Unsupported vertex format: " + Format);
			}

			unsigned long long Stride = FoundStride->second;
			if (VertexCount > 2000000 || VertexCount > (VertexData.size() - VertexStart) / Stride)
			{
				throw std::runtime_error("Invalid vertex count");
			}

			std::vector<Vertex> Vertices;
			Vertices.reserve(VertexCount);

			for (size_t Index = 0; Index < VertexCount; ++Index)
			{
				unsigned long long Offset = VertexStart + Index * Stride;
				Vector3 Position{BinaryData::Float32(VertexData, Offset),
								 BinaryData::Float32(VertexData, Offset + 4),
								 BinaryData::Float32(VertexData, Offset + 8)};
				Vector2 Uv{BinaryData::Float32(VertexData, Offset + 16),
						   BinaryData::Float32(VertexData, Offset + 20)};

				if (Stride == 37 || Stride == 40)
				{
					bool Packed = Stride == 40;
					std::array<size_t, 3> Bones{VertexData[Offset + 24 + (Packed ? 2 : 0)] / 3u,
												VertexData[Offset + 25] / 3u,
												VertexData[Offset + 24 + (Packed ? 0 : 2)] / 3u};
					unsigned long long WeightOffset = Offset + (Packed ? 30 : 27);
					std::array<float, 3> Weights{VertexData[WeightOffset] / 255.f,
												 VertexData[WeightOffset + 1] / 255.f, 0};
					Weights[2] = std::max(0.f, 1 - Weights[0] - Weights[1]);
					Vector3 Blended;
					float Total{};

					for (size_t Bone = 0; Bone < 3; ++Bone)
					{
						if (Bones[Bone] < Palette.size() && Weights[Bone] > 0)
						{
							if (decltype(Result.Nodes)::iterator Transform =
									Result.Nodes.find(Palette[Bones[Bone]]);
								Transform != Result.Nodes.end())
							{
								Blended =
									Blended + Transform->second.TransformPoint(Position) * Weights[Bone];
								Total += Weights[Bone];
							}

						}

					}

					if (Total > 1e-6f)
					{
						Position = Blended * (1 / Total);
					}

				}

				Vertices.push_back({Position, Uv});
			}

			Bytes const& IndexData = Primitives.at(Geometry.Text("primitive"));
			std::string IndexFormat = TextUtils::Lower(FixedString(IndexData, 0, 64));
			size_t IndexWidth = IndexFormat == "list32" ? 4 : 2;
			uint32_t IndexCount = BinaryData::U32(IndexData, 64), GroupCount = BinaryData::U32(IndexData, 68);
			if (IndexCount > 12000000 ||
				72ull + uint64_t(IndexCount) * IndexWidth + uint64_t(GroupCount) * 16 > IndexData.size())
			{
				throw std::runtime_error("Invalid mesh index count");
			}

			size_t GroupStart = 72 + size_t(IndexCount) * IndexWidth;

			for (Section const& Group : Geometry.Children)
			{
				if (Group.Name != "primitiveGroup")
				{
					continue;
				}

				size_t GroupIndex = size_t(std::stoul(Group.Value));
				if (GroupIndex >= GroupCount)
				{
					throw std::runtime_error("Invalid primitive group index");
				}

				uint32_t Start = BinaryData::U32(IndexData, GroupStart + GroupIndex * 16);
				uint32_t Count = BinaryData::U32(IndexData, GroupStart + GroupIndex * 16 + 4);
				uint32_t BaseVertex = BinaryData::U32(IndexData, GroupStart + GroupIndex * 16 + 8);
				if (uint64_t(Start) + uint64_t(Count) * 3 > IndexCount)
				{
					throw std::runtime_error("Primitive group exceeds indices");
				}

				MeshMaterial Material;
				Material.Component = Component;

				if (Section const* Node = Group.Child("material"))
				{
					Material.Zone = Node->Text("identifier");

					if (!Material.Zone.starts_with("armor_"))
					{
						std::string Kind = Node->Text("materialKind");
						if (!Kind.empty() && Kind != "0")
						{
							Material.Zone = "armor_" + Kind;
						}

					}

					for (Section const& Property : Node->Children)
					{
						if (Property.Name == "property" &&
							(TextUtils::Lower(Property.Value) == "diffusemap" ||
							 TextUtils::Lower(Property.Value) == "albedomap"))
						{
							Material.Texture = Property.Text("Texture");
						}

					}

				}

				uint32_t MaterialIndex = uint32_t(Result.Materials.size());
				Result.Materials.push_back(std::move(Material));

				for (size_t TriangleIndex = 0; TriangleIndex < Count; ++TriangleIndex)
				{
					MeshTriangle Triangle;
					Triangle.Material = MaterialIndex;
					Triangle.HasTextureCoordinates = true;

					for (size_t Corner = 0; Corner < 3; ++Corner)
					{
						size_t Address = 72 + (Start + TriangleIndex * 3 + Corner) * IndexWidth;
						uint32_t VertexIndex = IndexWidth == 4 ? BinaryData::U32(IndexData, Address)
															   : BinaryData::U16(IndexData, Address);
						if (VertexIndex >= Vertices.size() &&
							uint64_t(VertexIndex) + BaseVertex < Vertices.size())
						{
							VertexIndex += BaseVertex;
						}

						if (VertexIndex >= Vertices.size())
						{
							throw std::runtime_error("Triangle index exceeds vertex array");
						}

						Triangle.Positions[Corner] = Vertices[VertexIndex].Position;
						Triangle.TexCoords[Corner] = Vertices[VertexIndex].Uv;
					}

					Result.Triangles.push_back(std::move(Triangle));
				}

			}

		}

	}

	if (Result.Triangles.empty())
	{
		throw std::runtime_error("Visual model has no supported render geometry");
	}

	Result.ComputeBounds();

	return Result;
}

Bytes MeshCodec::WriteSdk(Mesh const& Geometry)
{
	Bytes Result;
	BinaryData::Append(Result, "WVSMESH2");
	BinaryData::Put16(Result, 2);
	BinaryData::Put16(Result, 0);
	BinaryData::Put32(Result, uint32_t(Geometry.Materials.size()));
	BinaryData::Put32(Result, uint32_t(Geometry.Materials.size()));
	BinaryData::Put32(Result, uint32_t(Geometry.Triangles.size()));

	for (bool Texture : {false, true})
	{
		for (MeshMaterial const& Material : Geometry.Materials)
		{
			std::string const& Text = Texture ? Material.Texture : Material.Component + "/" + Material.Zone;
			if (Text.size() > 65535)
			{
				throw std::runtime_error("SDK material name exceeds limit");
			}

			BinaryData::Put16(Result, uint16_t(Text.size()));
			BinaryData::Append(Result, Text);
		}

	}

	for (MeshTriangle const& Triangle : Geometry.Triangles)
	{
		for (Vector3 Position : Triangle.Positions)
		{
			WriteSdkFloat(Result, Position.X);
			WriteSdkFloat(Result, Position.Y);
			WriteSdkFloat(Result, Position.Z);
		}

		for (Vector2 Uv : Triangle.TexCoords)
		{
			WriteSdkFloat(Result, Uv.X);
			WriteSdkFloat(Result, Uv.Y);
		}

		BinaryData::Put32(Result, Triangle.Material);
		BinaryData::Put32(Result, Triangle.Material);
		Result.push_back(Triangle.HasTextureCoordinates ? 1 : 0);
	}

	return Result;
}
