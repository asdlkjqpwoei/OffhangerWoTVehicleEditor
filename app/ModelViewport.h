#pragma once
#include "Geometry.h"
#include "UiCommon.h"
#include <d3d11.h>
#include <DirectXMath.h>
#include <dxgi1_3.h>
#include <set>

class ModelViewport : public std::enable_shared_from_this<ModelViewport>
{
		struct DrawRange
		{
				uint32_t Material{}, FirstVertex{}, VertexCount{};
		};

		Controls::SwapChainPanel Panel{nullptr};
		winrt::com_ptr<ID3D11Device> Device;
		winrt::com_ptr<ID3D11DeviceContext> Context;
		winrt::com_ptr<IDXGISwapChain1> SwapChain;
		winrt::com_ptr<ID3D11RenderTargetView> Target;
		winrt::com_ptr<ID3D11DepthStencilView> Depth;
		winrt::com_ptr<ID3D11VertexShader> VertexShader;
		winrt::com_ptr<ID3D11PixelShader> PixelShader;
		winrt::com_ptr<ID3D11InputLayout> InputLayout;
		winrt::com_ptr<ID3D11Buffer> Vertices, Constants;
		winrt::com_ptr<ID3D11RasterizerState> Solid;
		std::vector<DrawRange> Ranges;
		std::shared_ptr<Mesh> Geometry;
		Vector3 Center;
		float Yaw = .5f, Pitch = .25f, Distance = 10, Radius = 3;
		float LastX{}, LastY{}, PressX{}, PressY{};
		uint32_t PixelWidth{}, PixelHeight{};
		bool Dragging{};
		bool Active = true;
		uint32_t SelectedMaterial = UINT32_MAX;

		std::function<void(uint32_t)> OnPicked;
		std::function<void(std::string const&)> OnError;

	protected:
		void Initialize();

		static void HandlePointerMoved(std::weak_ptr<ModelViewport> const& Weak,
			IInspectable const&,
			Xaml::Input::PointerRoutedEventArgs const& Arguments);
		static void HandlePointerPressed(std::weak_ptr<ModelViewport> const& Weak,
			IInspectable const&,
			Xaml::Input::PointerRoutedEventArgs const& Arguments);
		static void HandlePointerReleased(std::weak_ptr<ModelViewport> const& Weak,
			IInspectable const&,
			Xaml::Input::PointerRoutedEventArgs const& Arguments);
		static void HandlePointerWheelChanged(std::weak_ptr<ModelViewport> const& Weak,
			IInspectable const&,
			Xaml::Input::PointerRoutedEventArgs const& Arguments);
		static void RenderIfAlive(std::weak_ptr<ModelViewport> const& Weak);
		static void StopDraggingIfAlive(std::weak_ptr<ModelViewport> const& Weak);

		Vector3 Eye() const;
		DirectX::XMMATRIX ViewProjection() const;

		void Pick(float X, float Y);

		void Render();
		void Resize();

	public:
		inline Controls::SwapChainPanel Element() const { return Panel; }

		inline void SetOnError(std::function<void(std::string const&)> Handler)
		{
			OnError = std::move(Handler);
		}

		inline void SetOnPicked(std::function<void(uint32_t)> Handler) { OnPicked = std::move(Handler); }

		static std::shared_ptr<ModelViewport> Create();

		void Fit();

		void SelectMaterial(uint32_t Index);

		void SetActive(bool Enabled);
		void SetMesh(std::shared_ptr<Mesh> Mesh);
};
