#pragma once
#include "Catalog.h"
#include <array>
#include <cmath>
#include <limits>

struct Vector2
{
		float X{}, Y{};
};

struct Vector3
{
		float X{}, Y{}, Z{};

		Vector3 operator*(float Scale) const { return {X * Scale, Y * Scale, Z * Scale}; }

		Vector3 operator+(Vector3 Other) const { return {X + Other.X, Y + Other.Y, Z + Other.Z}; }

		Vector3 operator-(Vector3 Other) const { return {X - Other.X, Y - Other.Y, Z - Other.Z}; }

		static Vector3 Cross(Vector3 Left, Vector3 Right)
		{
			return {Left.Y * Right.Z - Left.Z * Right.Y,
				Left.Z * Right.X - Left.X * Right.Z,
				Left.X * Right.Y - Left.Y * Right.X};
		}

		static float Dot(Vector3 Left, Vector3 Right)
		{
			return Left.X * Right.X + Left.Y * Right.Y + Left.Z * Right.Z;
		}

		static Vector3 Normalized(Vector3 Value)
		{
			float Length = std::sqrt(Vector3::Dot(Value, Value));
			return Length > 1e-10f ? Value * (1 / Length) : Vector3{};
		}

		static Vector3 Parse(std::string const& Value);
};

struct Matrix4
{
		std::array<float, 16> Values{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

		static Matrix4 Translation(Vector3 Offset);

		Matrix4 operator*(Matrix4 const& Right) const;
		Vector3 TransformPoint(Vector3 Point) const;
};

struct MeshMaterial
{
		std::string Component;
		std::string Zone;
		std::string Texture;
		float Thickness{};
};

struct MeshTriangle
{
		std::array<Vector3, 3> Positions;
		std::array<Vector2, 3> TexCoords;
		uint32_t Material{};
		bool HasTextureCoordinates{};
};

struct Mesh
{
		std::vector<MeshTriangle> Triangles;
		std::vector<MeshMaterial> Materials;
		std::map<std::string, Matrix4> Nodes;
		std::vector<std::string> Diagnostics;
		Vector3 Minimum{}, Maximum{};

		void ComputeBounds();
		void Merge(Mesh Other);
		void Transform(Matrix4 const& Matrix);
};

struct ArmorHit
{
		size_t Triangle{};
		uint32_t Material{};
		float Distance{}, AngleDegrees{}, EffectiveThickness{};
		Vector3 Position;
};

// Uses explicit XML module choices. Empty module names select the stock entries.
struct AssemblySelection
{
		std::string Chassis, Turret, Gun;
		int TurretSlot{};
		bool Collision{};
};

class MeshCodec final
{
	public:
		MeshCodec() = delete;

		static Mesh ReadHavok(Bytes const& Bytes, std::string Component);
		static Mesh ReadSdk(Bytes const& Bytes);
		static Mesh ReadVisual(
			ResourceIndex const& Resources, std::string const& ModelPath, std::string Component);
		static Bytes WriteSdk(Mesh const& Mesh);
};

class VehicleModel final
{
	public:
		VehicleModel() = delete;

		static void ApplyArmorThickness(
			Mesh& Mesh, DataSection const& Definition, AssemblySelection const& Selection);
		static Mesh Build(Catalog const& Catalog,
			Vehicle const& Vehicle,
			DataSection const& Definition,
			AssemblySelection const& Selection = {});

		static std::vector<ArmorHit> IntersectArmor(
			Mesh const& Mesh, Vector3 Origin, Vector3 Direction, float NormalizationDegrees = 0);
};
