#include <algorithm>
#include <cfloat>
#include <cmath>
#include <irrlicht.h>
#include "game_config.h"
#include "game.h"
#include "fmt.h"
#include "client_card.h"
#include "client_field.h"
#include "materials.h"

// The board of three or four teams can be zoomed, moved, and narrowed down to one team's field. All of it is
// a zoom and shift of the finished picture, so pointing at cards keeps working through the camera.
namespace ygo {

namespace {
constexpr float MIN_ZOOM = 0.6f, MAX_ZOOM = 4.0f;

struct Bounds {
	irr::core::vector2df min{ FLT_MAX, FLT_MAX }, max{ -FLT_MAX, -FLT_MAX };
	void Add(irr::core::vector2df p) {
		min.set(std::min(min.X, p.X), std::min(min.Y, p.Y));
		max.set(std::max(max.X, p.X), std::max(max.Y, p.Y));
	}
};
// From the 1024x640 layout to screen positions from -1 to 1, y upwards
constexpr float LayoutX(float x) { return x / 512.0f - 1.0f; }
constexpr float LayoutY(float y) { return 1.0f - y / 320.0f; }
// The middle of the part of the window that the board has for itself
constexpr float CENTER_X = LayoutX(662.0f), CENTER_Y = LayoutY(310.0f);

irr::core::vector2df Unzoomed(const irr::core::vector3df& pos) {
	auto trans = mainGame->base_projection;
	trans *= mainGame->camera->getViewMatrix();
	irr::f32 p[4]{ pos.X, pos.Y, pos.Z, 1.0f };
	trans.multiplyWith1x4Matrix(p);
	const float w = p[3] == 0.0f ? 1.0f : 1.0f / p[3];
	return { p[0] * w, p[1] * w };
}
void AddSide(Bounds& bounds, int side, bool with_hand) {
	auto Add = [&](const irr::video::S3DVertex* zone) {
		for(int i = 0; i < 4; ++i)
			bounds.Add(Unzoomed(zone[i].Pos));
	};
	for(int i = 0; i < 7; ++i)
		Add(matManager.vFieldMzone[side][i]);
	for(int i = 0; i < 6; ++i)
		Add(matManager.getSzone()[side][i]);
	for(const auto* pile : { matManager.getDeck()[side], matManager.getExtra()[side], matManager.getGrave()[side], matManager.getRemove()[side] })
		Add(pile);
	if(mainGame->dField.skills[side])
		Add(matManager.getSkill()[side]);
	if(with_hand) { // see ClientField::GetCardDrawCoordinates
		const bool three = mainGame->Sides() == 3;
		const float x = three ? 2.8f : 2.4f, y = three ? 5.3f : 6.5f;
		bounds.Add(Unzoomed(mainGame->SidePoint(side, -x, y)));
		bounds.Add(Unzoomed(mainGame->SidePoint(side, x, y)));
	}
}
// The board can't be moved out of sight: a part of it stays in the middle
void KeepInSight(Game::BoardView& view) {
	Bounds board;
	for(int side = 0; side < mainGame->Sides(); ++side)
		AddSide(board, side, false);
	view.x = std::max(CENTER_X - board.max.X * view.zoom, std::min(CENTER_X - board.min.X * view.zoom, view.x));
	view.y = std::max(CENTER_Y - board.max.Y * view.zoom, std::min(CENTER_Y - board.min.Y * view.zoom, view.y));
}
// The zones and cards on the board that can be clicked to answer the current question, and whose they are.
// Returns a number that is different for every question, 0 without one
template<typename T>
uint64_t ForEachChoice(T&& check) {
	const auto& field = mainGame->dField;
	uint64_t question = 0;
	auto Add = [&question](uint64_t value) { question = (question ^ value) * 0x100000001b3 + 1; };
	switch(mainGame->dInfo.curMsg) {
	case MSG_SELECT_PLACE:
	case MSG_SELECT_DISFIELD:
		for(int side = 0; side < mainGame->Sides(); ++side) {
			for(int i = 0; i < 16; ++i) {
				if(i == 7 || !(field.selectable_field & (uint64_t{ 1 } << (16 * side + i))))
					continue;
				const auto* zone = i < 8 ? matManager.vFieldMzone[side][i] : matManager.getSzone()[side][i - 8];
				check((zone[0].Pos + zone[3].Pos) / 2.0f, side);
				Add(16 * side + i + 1);
			}
		}
		break;
	case MSG_SELECT_CARD:
	case MSG_SELECT_UNSELECT_CARD:
	case MSG_SELECT_TRIBUTE:
	case MSG_SELECT_COUNTER:
	case MSG_SELECT_SUM:
		if(mainGame->wCardSelect->isVisible()) // chosen in a window
			break;
		for(const auto* pcard : field.selectable_cards) {
			if(!pcard->is_selectable || !(pcard->location & (LOCATION_ONFIELD | LOCATION_HAND)))
				continue;
			check(pcard->curPos, pcard->controler);
			Add(reinterpret_cast<uintptr_t>(pcard));
		}
		break;
	default:
		break;
	}
	return question;
}
bool InSight(const irr::core::vector3df& pos, const Game::BoardView& view) {
	const auto p = Unzoomed(pos);
	const float x = p.X * view.zoom + view.x, y = p.Y * view.zoom + view.y;
	return x > LayoutX(310.0f) && x < LayoutX(1014.0f) && y > LayoutY(610.0f) && y < LayoutY(5.0f);
}
}

void Game::ApplyBoardView() {
	auto projection = base_projection;
	if(dInfo.isInDuel && dInfo.IsMulti()) {
		projection[0] *= board_view.zoom;
		projection[5] *= board_view.zoom;
		projection[8] = projection[8] * board_view.zoom + board_view.x;
		projection[9] = projection[9] * board_view.zoom + board_view.y;
	}
	camera->setProjectionMatrix(projection);
	should_refresh_hands = true;
}
void Game::ShowFullBoard() {
	board_view_target = {};
	board_view_side = -1;
	board_view_moved_for_choice = false;
}
void Game::ShowSideOnly(int side) {
	if(!dInfo.IsMulti() || side < 0 || side >= Sides())
		return;
	Bounds field;
	AddSide(field, side, side == 0);
	const float width = field.max.X - field.min.X, height = field.max.Y - field.min.Y;
	// Between the panels of the teams, either above each other or next to each other; whichever is larger
	struct Area { float left, top, right, bottom; };
	const Area areas[]{ { 304.0f, 97.0f, Sides() == 4 ? 910.0f : 950.0f, 522.0f }, { 458.0f, 22.0f, 866.0f, 612.0f } };
	BoardView best;
	best.zoom = 0.0f;
	for(const auto& area : areas) {
		const float left = LayoutX(area.left), right = LayoutX(area.right), top = LayoutY(area.top), bottom = LayoutY(area.bottom);
		const float zoom = std::min(MAX_ZOOM, std::min((right - left) / width, (top - bottom) / height));
		if(zoom > best.zoom) {
			best.zoom = zoom;
			best.x = (left + right - (field.min.X + field.max.X) * zoom) / 2.0f;
			best.y = (top + bottom - (field.min.Y + field.max.Y) * zoom) / 2.0f;
		}
	}
	board_view_target = best;
	board_view_side = side;
	board_view_moved_for_choice = false;
}
void Game::ToggleSideOnly(int side) {
	if(board_view_side == side)
		ShowFullBoard();
	else
		ShowSideOnly(side);
}
void Game::ZoomBoard(float factor, irr::core::vector2di around) {
	const float x = 2.0f * around.X / window_size.Width - 1.0f, y = 1.0f - 2.0f * around.Y / window_size.Height;
	auto& view = board_view_target;
	const float zoom = std::max(MIN_ZOOM, std::min(MAX_ZOOM, view.zoom * factor));
	view.x = x - (x - view.x) * zoom / view.zoom;
	view.y = y - (y - view.y) * zoom / view.zoom;
	view.zoom = zoom;
	KeepInSight(view);
	board_view_side = -1;
	board_view_moved_for_choice = false;
}
void Game::ZoomBoard(float factor) {
	const auto middle = Resize(662, 310, 662, 310).UpperLeftCorner;
	ZoomBoard(factor, middle);
}
void Game::MoveBoard(irr::core::vector2di pixels) {
	auto view = board_view;
	view.x += 2.0f * pixels.X / window_size.Width;
	view.y -= 2.0f * pixels.Y / window_size.Height;
	KeepInSight(view);
	board_view = board_view_target = view;
	board_view_side = -1;
	board_view_moved_for_choice = false;
	ApplyBoardView();
}
// Every frame, with gMutex held
void Game::UpdateBoardView(uint32_t delta_time) {
	// Something to choose that is out of sight: show it, and go back a moment after the last question.
	// Only once per question, so that the board can still be moved while choosing
	bool hidden = false, only_mine = true;
	const auto question = ForEachChoice([&](const irr::core::vector3df& pos, int side) {
		hidden = hidden || !InSight(pos, board_view_target);
		only_mine = only_mine && side == 0;
	});
	board_view_idle = question ? 0 : board_view_idle + delta_time;
	if(question && question != board_view_question && hidden) {
		const auto before = board_view_moved_for_choice ? board_view_before : board_view_target;
		const int side_before = board_view_moved_for_choice ? board_view_side_before : board_view_side;
		if(only_mine)
			ShowSideOnly(0);
		else
			ShowFullBoard();
		board_view_before = before;
		board_view_side_before = side_before;
		board_view_moved_for_choice = true;
	} else if(board_view_idle > 700 && board_view_moved_for_choice) {
		board_view_target = board_view_before;
		board_view_side = board_view_side_before;
		board_view_moved_for_choice = false;
	}
	board_view_question = question;

	if(board_view == board_view_target)
		return;
	const float step = 1.0f - std::exp(-static_cast<float>(delta_time) / 70.0f);
	auto Glide = [step](float& value, float target) {
		value += (target - value) * step;
		return std::abs(target - value) < 0.002f;
	};
	const bool zoomed = Glide(board_view.zoom, board_view_target.zoom);
	const bool moved_x = Glide(board_view.x, board_view_target.x), moved_y = Glide(board_view.y, board_view_target.y);
	if(zoomed && moved_x && moved_y)
		board_view = board_view_target;
	ApplyBoardView();
}
void Game::ResizeViewButtons() {
	btnViewFull->setRelativePosition(Resize(305, 446, 397, 464));
	btnViewMine->setRelativePosition(Resize(305, 466, 397, 484));
	btnViewOut->setRelativePosition(Resize(305, 486, 350, 504));
	btnViewIn->setRelativePosition(Resize(352, 486, 397, 504));
	btnViewMine->setText(dInfo.isReplay || dInfo.IsObserver() ? epro::format(L"{} field", SideName(0)).data() : L"My field");
}

}
