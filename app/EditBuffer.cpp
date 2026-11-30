#include "EditorWindow.h"

void EditorWindow::BindDeferredEdit(Controls::TextBox const& Input,
									std::function<bool(Controls::TextBox const&)> Commit)
{
	// Event handlers refer to their sender, so retired text boxes do not own themselves.
	Input.TextChanged(
		std::bind(&EditorWindow::OnDeferredTextChanged, this, std::move(Commit), std::placeholders::_1));

	Input.LostFocus(std::bind(&EditorWindow::OnDeferredTextLostFocus, this, std::placeholders::_1));
}

bool EditorWindow::FlushTextEdits(bool Force, void* Only)
{
	if (CommittingText)
	{
		return true;
	}

	std::chrono::steady_clock::time_point Now = std::chrono::steady_clock::now();
	std::vector<void*> Ready;

	for (const std::pair<void* const, EditorWindow::PendingTextEdit>& Pair : PendingTextEdits)
	{
		void* const& Key = Pair.first;
		const EditorWindow::PendingTextEdit& Edit = Pair.second;

		if ((!Only || Key == Only) &&
			(Force || (!Edit.Invalid && Now - Edit.Changed >= std::chrono::seconds(5))))
		{
			Ready.push_back(Key);
		}

	}

	bool Valid = true;
	CommittingText = true;

	for (void* Key : Ready)
	{
		PendingTextEdit Edit = std::move(PendingTextEdits.at(Key));
		PendingTextEdits.erase(Key);

		if (Controls::TextBox Input = Edit.Input.get())
		{
			try
			{
				if (Edit.Commit(Input))
				{
					continue;
				}

			}
			catch (std::exception const& Error)
			{
				SetStatus(UiText::HString(Error.what()));
			}
			catch (winrt::hresult_error const& Error)
			{
				SetStatus(Error.message());
			}

			Edit.Invalid = true;
			PendingTextEdits.emplace(Key, std::move(Edit));
			Valid = false;
		}

	}

	CommittingText = false;

	return Valid;
}

void EditorWindow::OnDeferredTextChanged(std::function<bool(Controls::TextBox const&)> const& Commit,
										 IInspectable const& Sender)
{
	if (CommittingText || Working)
	{
		return;
	}

	Controls::TextBox Input = Sender.as<Controls::TextBox>();
	if (Input == ArmorThickness && UpdatingArmor)
	{
		return;
	}

	if (!Input.IsReadOnly())
	{
		PendingTextEdits[winrt::get_abi(Input)] = {winrt::make_weak(Input), Commit,
												   std::chrono::steady_clock::now(), false};
	}
}

void EditorWindow::OnDeferredTextLostFocus(IInspectable const& Sender)
{
	if (!Working)
	{
		FlushTextEdits(true, winrt::get_abi(Sender.as<Controls::TextBox>()));
	}
}

void EditorWindow::RequireTextEdits()
{
	if (!FlushTextEdits())
	{
		throw std::runtime_error(UiText::String(Tr("Parameters.InvalidInput")));
	}
}

void EditorWindow::SetWorking(bool Value, char const* StatusKey)
{
	Working = Value;
	Busy.IsActive(Value);
	WorkProgress.IsIndeterminate(Value);
	WorkProgress.Visibility(Value ? Xaml::Visibility::Visible : Xaml::Visibility::Collapsed);
	Navigation.IsEnabled(!Value);
	if (StatusKey)
	{
		SetStatus(Tr(StatusKey));
	}
}
