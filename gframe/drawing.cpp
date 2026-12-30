#include "game_config.h"
#include <irrlicht.h>
#include "game.h"
#include "materials.h"
#include "client_card.h"
#include "deck_manager.h"
#include "duelclient.h"
#include "CGUITTFont/CGUITTFont.h"
#include "CGUIImageButton/CGUIImageButton.h"
#include "custom_skin_enum.h"
#include "image_manager.h"
#include "fmt.h"

namespace ygo {
template<typename T>
inline void DrawShadowTextPos(irr::gui::CGUITTFont* font, const T& text, const irr::core::recti& shadowposition, const irr::core::recti& mainposition,
					   irr::video::SColor color = 0xffffffff, irr::video::SColor shadowcolor = 0xff000000, bool hcenter = false, bool vcenter = false, const irr::core::recti* clip = nullptr) {
	font->drawustring(text, shadowposition, shadowcolor, hcenter, vcenter, clip);
	font->drawustring(text, mainposition, color, hcenter, vcenter, clip);
}
//We don't want multiple function signatures per argument combination
template<typename T, typename... Args>
ForceInline void DrawShadowText(irr::gui::CGUITTFont* font, const T& text, const irr::core::recti& shadowposition, const irr::core::recti& padding, Args&&... args) {
	const irr::core::recti position(shadowposition.UpperLeftCorner.X + padding.UpperLeftCorner.X, shadowposition.UpperLeftCorner.Y + padding.UpperLeftCorner.Y,
									shadowposition.LowerRightCorner.X + padding.LowerRightCorner.X, shadowposition.LowerRightCorner.Y + padding.LowerRightCorner.Y);
	DrawShadowTextPos(font, text, shadowposition, position, std::forward<Args>(args)...);
}
// The edges of a flat shape as triangles, `width` pixels wide, each from `from` to `to` of its length.
// The driver's own thick lines are far too slow for one per card: with Direct3D 9 each is a D3DXLine, and a
// few hundred a frame make the graphics driver wait, which took 3 players per team down to 10 FPS.
void Game::DrawEdges(const irr::video::S3DVertex* quad, float width, irr::video::SColor color, float from, float to) {
	const auto transform = driver->getTransform(irr::video::ETS_PROJECTION) * driver->getTransform(irr::video::ETS_VIEW) * driver->getTransform(irr::video::ETS_WORLD);
	const auto screen = driver->getScreenSize();
	auto Project = [&](const irr::core::vector3df& pos, irr::core::vector2df& out) {
		irr::f32 t[4];
		transform.transformVect(t, pos);
		if(t[3] < 0.001f)
			return false;
		out.set(t[0] / t[3] * screen.Width / 2, t[1] / t[3] * screen.Height / 2);
		return true;
	};
	irr::video::S3DVertex vertices[16];
	irr::u16 indices[24];
	static constexpr int CORNERS[]{ 0, 1, 3, 2 };
	int count = 0;
	for(int edge = 0; edge < 4; ++edge) {
		const auto& begin = quad[CORNERS[edge]].Pos;
		const auto side = quad[CORNERS[(edge + 1) % 4]].Pos - begin;
		if(side.getLengthSQ() < 1e-6f)
			continue;
		auto along = side;
		along.normalize();
		const irr::core::vector3df across(-along.Y, along.X, 0);
		// How long a step across the line is on the screen
		const auto middle = begin + side * 0.5f;
		irr::core::vector2df p1, p2;
		if(!Project(middle, p1) || !Project(middle + across * 0.1f, p2))
			continue;
		const float half = std::min(0.1f, 0.1f * width / 2 / std::max(0.01f, p1.getDistanceFrom(p2)));
		const auto start = begin + side * from - along * half, end = begin + side * to + along * half;
		const irr::core::vector3df corners[]{ start - across * half, end - across * half, start + across * half, end + across * half };
		for(int i = 0; i < 4; ++i)
			vertices[4 * count + i] = irr::video::S3DVertex(corners[i], quad[0].Normal, 0xffffffff, {});
		for(int i = 0; i < 6; ++i)
			indices[6 * count + i] = static_cast<irr::u16>(4 * count + matManager.iRectangle[i]);
		++count;
	}
	if(!count)
		return;
	auto material = matManager.mSelField;
	material.AmbientColor = 0xff000000 | color.color;
	material.DiffuseColor = color.getAlpha() << 24;
	material.BackfaceCulling = false;
	material.ZBuffer = irr::video::ECFN_DISABLED;
	driver->setMaterial(material);
	driver->drawVertexPrimitiveList(vertices, 4 * count, indices, 2 * count);
}
void Game::DrawSelectionLine(const Materials::QuadVertex vec, bool strip, int width, irr::video::SColor color) {
	if(!strip) {
		DrawEdges(vec, static_cast<float>(width), color);
		return;
	}
	driver->setMaterial(matManager.mOutLine);
	if(!gGameConfig->dotted_lines) {
		int pattern = linePatternD3D - 14;
		bool swap = false;
		if(linePatternD3D < 15) {
			pattern += 15;
			swap = true;
		}
		const float part = pattern / 15.0f;
		DrawEdges(vec, static_cast<float>(width), color, swap ? part : 0.0f, swap ? 1.0f : part);
	} else {
		const std::array<irr::core::vector3df, 4> pos{ vec[0].Pos, vec[1].Pos, vec[3].Pos, vec[2].Pos };
		driver->draw3DShapeW(pos.data(), static_cast<irr::u32>(pos.size()), color, width, linePatternGL);
	}
}
// Every zone in the mask (see ClientField::selectable_field) that is on the board
template<typename T>
static void ForEachZone(uint64_t zones, T&& draw) {
	for(int side = 0; side < mainGame->Sides(); ++side) {
		for(int i = 0; i < 16; ++i) {
			const auto flag = uint64_t{ 1 } << (16 * side + i);
			if((zones & flag) && i != 7)
				draw(i < 8 ? matManager.vFieldMzone[side][i] : matManager.getSzone()[side][i - 8], flag);
		}
	}
}
// Three or four teams: each side's colour on the board and on its panel
static constexpr irr::u32 SIDE_COLORS[]{ 0x4aa3ff, 0xff5a50, 0x4fd070, 0xf0b840 };
static irr::video::SColor SideColor(int side, irr::u32 alpha) {
	return irr::video::SColor((alpha << 24) | (mainGame->dInfo.team_out[side] ? 0x707070 : SIDE_COLORS[side]));
}
void Game::DrawMultiBoard() {
	// Darkened, or the zones are lost on a bright background picture
	driver->draw2DRectangle(irr::video::SColor(0xb00a0a12), Resize(302, 0, 1024, 640));
	driver->setTransform(irr::video::ETS_WORLD, irr::core::IdentityMatrix);
	auto zone_material = matManager.mSelField;
	auto DrawZone = [&](const irr::video::S3DVertex* zone, int side, irr::u32 alpha) {
		zone_material.AmbientColor = SideColor(side, 0xff);
		zone_material.DiffuseColor = alpha << 24;
		driver->setMaterial(zone_material);
		driver->drawVertexPrimitiveList(zone, 4, matManager.iRectangle, 2);
		DrawEdges(zone, 1.0f, SideColor(side, 0xd0));
	};
	for(int side = 0; side < Sides(); ++side) {
		for(int i = 0; i < 5; ++i) {
			DrawZone(matManager.vFieldMzone[side][i], side, 0x48);
			DrawZone(matManager.getSzone()[side][i], side, 0x28);
		}
		DrawZone(matManager.getSzone()[side][5], side, 0x28);
		if(dInfo.HasFieldFlag(DUEL_EMZONE)) {
			DrawZone(matManager.vMultiEmz[side][0], side, 0x60);
			DrawZone(matManager.vMultiEmz[side][1], side, 0x60);
		}
		for(auto* pile : { matManager.getDeck()[side], matManager.getExtra()[side], matManager.getGrave()[side], matManager.getRemove()[side] })
			DrawZone(pile, side, 0x18);
	}
}
// Where a team's name, LP and duelists are shown
irr::core::recti Game::TeamPanelRect(int side) {
	const int rows = std::max<int>(1, dInfo.team_sizes[CoreTeam(static_cast<uint8_t>(side))]);
	const int height = 46 + 15 * rows;
	// In the corner clockwise of the team's side. With four teams the board needs more of the width
	const bool four = Sides() == 4;
	const bool right = side >= 2, bottom = side == 0 || side == 3;
	const int width = four ? 140 : 150;
	const int x = right ? 1020 - width : 304, y = bottom ? 614 - height : 6; // above the chat box
	return Resize(x, y, x + width, y + height);
}
void Game::DrawTeamPanels() {
	for(int side = 0; side < Sides(); ++side) {
		const auto core_team = CoreTeam(static_cast<uint8_t>(side));
		const auto panel = TeamPanelRect(side);
		const auto x1 = panel.UpperLeftCorner.X, y1 = panel.UpperLeftCorner.Y, x2 = panel.LowerRightCorner.X;
		const bool out = dInfo.team_out[side], turn = dInfo.turn_team == core_team && !out;
		auto Row = [&](int top, int bottom) {
			return irr::core::recti(x1 + ResizeX(6), y1 + ResizeY(top), x2 - ResizeX(6), y1 + ResizeY(bottom));
		};
		// At the right end of the first row
		auto Tag = [&](const wchar_t* text) {
			auto row = Row(3, 19);
			row.UpperLeftCorner.X = row.LowerRightCorner.X - static_cast<irr::s32>(textFont->getDimensionustring(text).Width);
			return row;
		};
		const bool bottom = side == 0 || side == 3;
		driver->draw2DRectangle(irr::video::SColor(turn ? 0xc0303030 : 0xa0101010), panel);
		driver->draw2DRectangleOutline(panel, turn ? irr::video::SColor(0xffffe060) : SideColor(side, 0xff));
		textFont->drawustring(SideName(side), Row(3, 19), SideColor(side, 0xff), false, true);
		if(out)
			textFont->drawustring(L"OUT", Tag(L"OUT"), 0xffff6060, false, true, &panel);
		else if(turn)
			textFont->drawustring(L"TURN", Tag(L"TURN"), 0xffffe060, false, true, &panel);
		if(dInfo.battle_token[side]) {
			// Battle Token: safe from direct attacks. Hangs on the panel's inner edge
			const auto edge = bottom ? y1 - ResizeY(18) : panel.LowerRightCorner.Y;
			const irr::core::recti badge(x1, edge, x2, edge + ResizeY(18));
			driver->draw2DRectangle(irr::video::SColor(0xffd8a020), badge);
			driver->draw2DRectangleOutline(badge, 0xfffff0a0);
			textFont->drawustring(L"BATTLE TOKEN", badge, 0xff201000, true, true);
		}
		const auto bar = Row(21, 37);
		driver->draw2DRectangle(irr::video::SColor(0xff202020), bar);
		if(dInfo.lp[side] > 0) {
			auto filled = bar;
			const double part = std::min(1.0, dInfo.lp[side] / static_cast<double>(std::max(1, dInfo.startlp)));
			filled.LowerRightCorner.X = bar.UpperLeftCorner.X + static_cast<irr::s32>(bar.getWidth() * part);
			driver->draw2DRectangle(SideColor(side, 0xb0), filled);
		}
		driver->draw2DRectangleOutline(bar, SideColor(side, 0xff));
		DrawShadowText(numFont, dInfo.strLP[side], bar, Resize(0, 1, 2, 0), 0xffffffff, 0xff000000, true, true);
		if(dInfo.time_limit && !dInfo.isReplay && !dInfo.isSingleMode && !out) {
			auto time = Row(38, 41);
			time.LowerRightCorner.X = time.UpperLeftCorner.X + time.getWidth() * std::min<int>(dInfo.time_left[side], dInfo.time_limit) / dInfo.time_limit;
			driver->draw2DRectangle(irr::video::SColor(0xffe0e0e0), time);
		}
		for(int duelist = 0; duelist < 3 && duelist < dInfo.team_sizes[core_team]; ++duelist) {
			const bool me = side == 0 && duelist == dInfo.team_duelist && !dInfo.isReplay;
			textFont->drawustring(dInfo.team_names[core_team][duelist], Row(42 + 15 * duelist, 57 + 15 * duelist),
				out ? 0xff808080 : me ? 0xffffffff : 0xffc8c8c8, false, true, &panel);
		}
		if(lpcstring.size() && lpplayer == side) {
			const auto badge = dInfo.battle_token[side] ? ResizeY(18) : 0;
			const auto top = bottom ? y1 - badge - ResizeY(44) : panel.LowerRightCorner.Y + badge;
			const irr::core::recti change(x1, top, x2, top + ResizeY(44));
			DrawShadowText(lpcFont, lpcstring, change, Resize(0, 2, 2, 0), (lpcalpha << 24) | lpccolor, (lpcalpha << 24) | 0x00ffffff, true);
		}
	}
}
// The roll for who picks the turn order: a row per lobby team with its die
void Game::DrawDice() {
	const auto teams = dInfo.team_count;
	if(!dInfo.IsMulti() || dInfo.isStarted || dice.rounds.empty() || dice.round >= dice.rounds.size())
		return;
	constexpr int X1 = 503, X2 = 823, Y = 110, ROW = 40;
	const auto& rolls = dice.rounds[dice.round];
	const auto panel = Resize(X1, Y, X2, Y + 40 + ROW * teams);
	driver->draw2DRectangle(irr::video::SColor(0xe0101018), panel);
	driver->draw2DRectangleOutline(panel, irr::video::SColor(0xffc0c0c0));
	std::wstring title = dice.round ? L"Tie for the highest roll: roll again" : L"The highest roll picks the turn order";
	if(dice.winner >= 0)
		title = epro::format(L"{} picks the turn order", LobbyTeamName(dice.winner));
	textFont->drawustring(title, Resize(X1, Y + 6, X2, Y + 32), 0xffffffff, true, true, &panel);
	for(int team = 0; team < teams; ++team) {
		const int y = Y + 36 + ROW * team;
		const bool won = dice.winner == team, out = !rolls[team];
		if(won)
			driver->draw2DRectangle(irr::video::SColor(0x60d8a020), Resize(X1 + 4, y, X2 - 4, y + ROW - 2));
		std::wstring names;
		const int size = std::max(dInfo.team1, 1);
		for(int seat = team * size; seat < (team + 1) * size; ++seat) {
			const auto& list = seat < size ? dInfo.selfnames : dInfo.opponames;
			const size_t index = seat < size ? seat : seat - size;
			if(index < list.size())
				names += (names.empty() ? L"" : L", ") + list[index];
		}
		const irr::video::SColor color = won ? 0xffffe060 : out ? 0xff808080 : 0xffffffff;
		const auto text = Resize(X1 + 12, y + 2, X2 - 52, y + 19), below = Resize(X1 + 12, y + 19, X2 - 52, y + 36);
		textFont->drawustring(LobbyTeamName(team), text, color, false, true, &text);
		textFont->drawustring(names, below, out ? 0xff707070 : 0xffb8b8b8, false, true, &below);
		// A team that is out of a later round keeps its last roll, greyed
		int face = rolls[team];
		for(size_t round = dice.round; !face && round > 0;)
			face = dice.rounds[--round][team];
		if(dice.rolling && !out)
			face = 1 + static_cast<int>((device->getTimer()->getRealTime() / 70 + team * 2) % 6);
		const int left = X2 - 44, top = y + 3;
		driver->draw2DRectangle(irr::video::SColor(out ? 0xff707070 : 0xfff4f4f4), Resize(left, top, left + 32, top + 32));
		driver->draw2DRectangleOutline(Resize(left, top, left + 32, top + 32), irr::video::SColor(won ? 0xffffe060 : 0xff303030));
		auto Pip = [&](int column, int row) {
			const int px = left + 4 + 9 * column, py = top + 4 + 9 * row;
			driver->draw2DRectangle(irr::video::SColor(0xff202020), Resize(px, py, px + 6, py + 6));
		};
		if(face % 2) Pip(1, 1);
		if(face > 1) { Pip(0, 0); Pip(2, 2); }
		if(face > 3) { Pip(2, 0); Pip(0, 2); }
		if(face == 6) { Pip(0, 1); Pip(2, 1); }
	}
}
void Game::DrawBackGround() {
	static float selFieldAlpha = 255;
	static float selFieldDAlpha = -10;
	//draw field spell card
	driver->setTransform(irr::video::ETS_WORLD, irr::core::IdentityMatrix);
	auto tfield = [dfield = dInfo.duel_field] {
		switch(dfield) {
		case 1:
		case 2:
			return 2;
		case 3:
			return 0;
		case 4:
			return 1;
		default:
			return 3;
		}
	}();
	auto DrawTextureRect = [this](Materials::QuadVertex vertices, irr::video::ITexture* texture) {
		matManager.mTexture.setTexture(0, texture);
		driver->setMaterial(matManager.mTexture);
		driver->drawVertexPrimitiveList(vertices, 4, matManager.iRectangle, 2);
	};
	const int three_columns = dInfo.HasFieldFlag(DUEL_3_COLUMNS_FIELD);
	auto DrawFieldSpell = [&]() -> bool {
		if(!gGameConfig->draw_field_spell)
			return false;
		uint32_t fieldcode1 = 0;
		if(dField.szone[0][5] && dField.szone[0][5]->position & POS_FACEUP)
			fieldcode1 = dField.szone[0][5]->code;
		uint32_t fieldcode2 = 0;
		if(dField.szone[1][5] && dField.szone[1][5]->position & POS_FACEUP)
			fieldcode2 = dField.szone[1][5]->code;
		auto both = fieldcode1 | fieldcode2;
		if(both == 0)
			return false;
		if(fieldcode1 == 0 || fieldcode2 == 0 || fieldcode1 == fieldcode2) {
			auto* texture = imageManager.GetTextureField(both);
			if(texture)
				DrawTextureRect(matManager.vFieldSpell[three_columns], texture);
			return texture;
		}
		auto* texture1 = imageManager.GetTextureField(fieldcode1);
		if(texture1)
			DrawTextureRect(matManager.vFieldSpell1[three_columns], texture1);
		auto texture2 = imageManager.GetTextureField(fieldcode2);
		if(texture2)
			DrawTextureRect(matManager.vFieldSpell2[three_columns], texture2);
		return texture1 || texture2;
	};

	//draw field
	if(dInfo.IsMulti())
		DrawMultiBoard();
	else
		DrawTextureRect(matManager.vField, DrawFieldSpell() ? imageManager.tFieldTransparent[three_columns][tfield] : imageManager.tField[three_columns][tfield]);

	driver->setMaterial(matManager.mBackLine);
	//select field
	if((dInfo.curMsg == MSG_SELECT_PLACE || dInfo.curMsg == MSG_SELECT_DISFIELD || dInfo.curMsg == MSG_HINT) && dField.selectable_field) {
		irr::video::SColor outline_color = skin::DUELFIELD_SELECTABLE_FIELD_OUTLINE_VAL;
		ForEachZone(dField.selectable_field, [&](const irr::video::S3DVertex* zone, uint64_t flag) {
			DrawSelectionLine(zone, !(dField.selected_field & flag), 2, outline_color);
		});
	}
	//disabled field
	{
		irr::video::SColor disabled_color = skin::DUELFIELD_DISABLED_FIELD_COLOR_VAL;
		ForEachZone(dField.disabled_field, [&](const irr::video::S3DVertex* zone, uint64_t) {
			driver->draw3DLine(zone[0].Pos, zone[3].Pos, disabled_color);
			driver->draw3DLine(zone[1].Pos, zone[2].Pos, disabled_color);
		});
	}
	auto setAlpha = [](irr::video::SMaterial& material, const irr::video::SColor& color) {
		uint32_t endalpha = std::round(color.getAlpha() * (selFieldAlpha - 5.0) * (0.005));
		material.DiffuseColor = endalpha << 24;
		material.AmbientColor = color;
	};
	//current sel
	if(dField.hovered_location == 0 || dField.hovered_location == LOCATION_HAND || dField.hovered_location == POSITION_HINT)
		return;
	if(!dInfo.HasFieldFlag(DUEL_EMZONE) && dField.hovered_location == LOCATION_MZONE && dField.hovered_sequence > 4)
		return;
	if((!dInfo.HasFieldFlag(DUEL_SEPARATE_PZONE) && dField.hovered_location == LOCATION_SZONE && dField.hovered_sequence > 5))
		return;
	setAlpha(matManager.mLinkedField, skin::DUELFIELD_LINKED_VAL);
	setAlpha(matManager.mMutualLinkedField, skin::DUELFIELD_MUTUAL_LINKED_VAL);
	selFieldAlpha += selFieldDAlpha * (float)delta_time * 60.0f / 1000.0f;
	if(selFieldAlpha <= 5) {
		selFieldAlpha = 5;
		selFieldDAlpha = 10;
	}
	if(selFieldAlpha >= 205) {
		selFieldAlpha = 205;
		selFieldDAlpha = -10;
	}
	setAlpha(matManager.mSelField, skin::DUELFIELD_HOVERED_VAL);
	const irr::video::S3DVertex* vertex = nullptr;
	if(dField.hovered_location == LOCATION_DECK)
		vertex = matManager.getDeck()[dField.hovered_controler];
	else if(dField.hovered_location == LOCATION_MZONE) {
		vertex = matManager.vFieldMzone[dField.hovered_controler][dField.hovered_sequence];
		ClientCard* pcard = dField.mzone[dField.hovered_controler][dField.hovered_sequence];
		if(pcard && (pcard->type & TYPE_LINK) && (pcard->position & POS_FACEUP)) {
			DrawLinkedZones(pcard);
		}
	} else if(dField.hovered_location == LOCATION_SZONE) {
		vertex = matManager.getSzone()[dField.hovered_controler][dField.hovered_sequence];
		ClientCard* pcard = dField.szone[dField.hovered_controler][dField.hovered_sequence];
		if(pcard && (pcard->type & TYPE_LINK) && (pcard->position & POS_FACEUP))
			DrawLinkedZones(pcard);
	} else if(dField.hovered_location == LOCATION_GRAVE)
		vertex = matManager.getGrave()[dField.hovered_controler];
	else if(dField.hovered_location == LOCATION_REMOVED)
		vertex = matManager.getRemove()[dField.hovered_controler];
	else if(dField.hovered_location == LOCATION_EXTRA)
		vertex = matManager.getExtra()[dField.hovered_controler];
	if(!vertex)
		return;
	driver->setMaterial(matManager.mSelField);
	driver->drawVertexPrimitiveList(vertex, 4, matManager.iRectangle, 2);
}
void Game::DrawLinkedZones(ClientCard* pcard) {
	auto CheckMutual = [&](ClientCard* pcard, int mark)->bool {
		driver->setMaterial(matManager.mLinkedField);
		if(pcard && pcard->type & TYPE_LINK && pcard->link_marker & mark) {
			driver->setMaterial(matManager.mMutualLinkedField);
			return true;
		}
		return false;
	};
	const int mark = pcard->link_marker;
	// The team on the other side of an Extra Monster Zone of the hovered card's team
	auto Across = [this](int sequence) { return (dField.hovered_controler + (sequence == 5 ? 1 : Sides() - 1)) % Sides(); };
	ClientCard* pcard2;
	const uint32_t three_columns = dInfo.HasFieldFlag(DUEL_3_COLUMNS_FIELD);
	if(dField.hovered_location == LOCATION_SZONE) {
		if(dField.hovered_sequence > 4)
			return;
		if(mark & LINK_MARKER_TOP_LEFT && dField.hovered_sequence > (0 + three_columns)) {
			pcard2 = dField.mzone[dField.hovered_controler][dField.hovered_sequence - 1];
			CheckMutual(pcard2, LINK_MARKER_BOTTOM_RIGHT);
			driver->drawVertexPrimitiveList(&matManager.vFieldMzone[dField.hovered_controler][dField.hovered_sequence - 1], 4, matManager.iRectangle, 2);
		}
		if(mark & LINK_MARKER_TOP) {
			pcard2 = dField.mzone[dField.hovered_controler][dField.hovered_sequence];
			CheckMutual(pcard2, LINK_MARKER_BOTTOM);
			driver->drawVertexPrimitiveList(&matManager.vFieldMzone[dField.hovered_controler][dField.hovered_sequence], 4, matManager.iRectangle, 2);
		}
		if(mark & LINK_MARKER_TOP_RIGHT && dField.hovered_sequence < (4 - three_columns)) {
			pcard2 = dField.mzone[dField.hovered_controler][dField.hovered_sequence + 1];
			CheckMutual(pcard2, LINK_MARKER_BOTTOM_LEFT);
			driver->drawVertexPrimitiveList(&matManager.vFieldMzone[dField.hovered_controler][dField.hovered_sequence + 1], 4, matManager.iRectangle, 2);
		}
		if(mark & LINK_MARKER_LEFT && dField.hovered_sequence >(0 + three_columns)) {
			pcard2 = dField.szone[dField.hovered_controler][dField.hovered_sequence - 1];
			CheckMutual(pcard2, LINK_MARKER_RIGHT);
			driver->drawVertexPrimitiveList(&matManager.getSzone()[dField.hovered_controler][dField.hovered_sequence - 1], 4, matManager.iRectangle, 2);
		}
		if(mark & LINK_MARKER_RIGHT && dField.hovered_sequence < (4 - three_columns)) {
			pcard2 = dField.szone[dField.hovered_controler][dField.hovered_sequence + 1];
			CheckMutual(pcard2, LINK_MARKER_LEFT);
			driver->drawVertexPrimitiveList(&matManager.getSzone()[dField.hovered_controler][dField.hovered_sequence + 1], 4, matManager.iRectangle, 2);
		}
		return;
	}
	if (dField.hovered_sequence < 5) {
		if (mark & LINK_MARKER_LEFT && dField.hovered_sequence > (0 + three_columns)) {
			pcard2 = dField.mzone[dField.hovered_controler][dField.hovered_sequence - 1];
			CheckMutual(pcard2, LINK_MARKER_RIGHT);
			driver->drawVertexPrimitiveList(&matManager.vFieldMzone[dField.hovered_controler][dField.hovered_sequence - 1], 4, matManager.iRectangle, 2);
		}
		if (mark & LINK_MARKER_RIGHT && dField.hovered_sequence < (4 - three_columns)) {
			pcard2 = dField.mzone[dField.hovered_controler][dField.hovered_sequence + 1];
			CheckMutual(pcard2, LINK_MARKER_LEFT);
			driver->drawVertexPrimitiveList(&matManager.vFieldMzone[dField.hovered_controler][dField.hovered_sequence + 1], 4, matManager.iRectangle, 2);
		}
		if(mark & LINK_MARKER_BOTTOM_LEFT && dField.hovered_sequence > (0 + three_columns)) {
			pcard2 = dField.szone[dField.hovered_controler][dField.hovered_sequence - 1];
			if(CheckMutual(pcard2, LINK_MARKER_TOP_RIGHT))
				driver->drawVertexPrimitiveList(&matManager.getSzone()[dField.hovered_controler][dField.hovered_sequence - 1], 4, matManager.iRectangle, 2);
		}
		if(mark & LINK_MARKER_BOTTOM_RIGHT && dField.hovered_sequence < (4 - three_columns)) {
			pcard2 = dField.szone[dField.hovered_controler][dField.hovered_sequence + 1];
			if(CheckMutual(pcard2, LINK_MARKER_TOP_LEFT))
				driver->drawVertexPrimitiveList(&matManager.getSzone()[dField.hovered_controler][dField.hovered_sequence + 1], 4, matManager.iRectangle, 2);
		}
		if(mark & LINK_MARKER_BOTTOM) {
			pcard2 = dField.szone[dField.hovered_controler][dField.hovered_sequence];
			if(CheckMutual(pcard2, LINK_MARKER_TOP))
				driver->drawVertexPrimitiveList(&matManager.getSzone()[dField.hovered_controler][dField.hovered_sequence], 4, matManager.iRectangle, 2);
		}
		if(dInfo.HasFieldFlag(DUEL_EMZONE)) {
			if ((mark & LINK_MARKER_TOP_LEFT && dField.hovered_sequence == 2)
				|| (mark & LINK_MARKER_TOP && dField.hovered_sequence == 1)
				|| (mark & LINK_MARKER_TOP_RIGHT && dField.hovered_sequence == 0)) {
				int other_mark = (dField.hovered_sequence == 2) ? LINK_MARKER_BOTTOM_RIGHT : (dField.hovered_sequence == 1) ? LINK_MARKER_BOTTOM : LINK_MARKER_BOTTOM_LEFT;
				pcard2 = dField.mzone[dField.hovered_controler][5];
				if (!pcard2) {
					pcard2 = dField.mzone[Across(5)][6];
					other_mark = (dField.hovered_sequence == 2) ? LINK_MARKER_TOP_LEFT : (dField.hovered_sequence == 1) ? LINK_MARKER_TOP : LINK_MARKER_TOP_RIGHT;
				}
				CheckMutual(pcard2, other_mark);
				driver->drawVertexPrimitiveList(&matManager.vFieldMzone[dField.hovered_controler][5], 4, matManager.iRectangle, 2);
			}
			if ((mark & LINK_MARKER_TOP_LEFT && dField.hovered_sequence == 4)
				|| (mark & LINK_MARKER_TOP && dField.hovered_sequence == 3)
				|| (mark & LINK_MARKER_TOP_RIGHT && dField.hovered_sequence == 2)) {
				int other_mark = (dField.hovered_sequence == 4) ? LINK_MARKER_BOTTOM_RIGHT : (dField.hovered_sequence == 3) ? LINK_MARKER_BOTTOM : LINK_MARKER_BOTTOM_LEFT;
				pcard2 = dField.mzone[dField.hovered_controler][6];
				if (!pcard2) {
					pcard2 = dField.mzone[Across(6)][5];
					other_mark = (dField.hovered_sequence == 4) ? LINK_MARKER_TOP_LEFT : (dField.hovered_sequence == 3) ? LINK_MARKER_TOP : LINK_MARKER_TOP_RIGHT;
				}
				CheckMutual(pcard2, other_mark);
				driver->drawVertexPrimitiveList(&matManager.vFieldMzone[dField.hovered_controler][6], 4, matManager.iRectangle, 2);
			}
		}
	} else {
		int swap = (dField.hovered_sequence == 5) ? 0 : 2;
		if (mark & LINK_MARKER_BOTTOM_LEFT && !(three_columns && swap == 0)) {
			pcard2 = dField.mzone[dField.hovered_controler][0 + swap];
			CheckMutual(pcard2, LINK_MARKER_TOP_RIGHT);
			driver->drawVertexPrimitiveList(&matManager.vFieldMzone[dField.hovered_controler][0 + swap], 4, matManager.iRectangle, 2);
		}
		if (mark & LINK_MARKER_BOTTOM) {
			pcard2 = dField.mzone[dField.hovered_controler][1 + swap];
			CheckMutual(pcard2, LINK_MARKER_TOP);
			driver->drawVertexPrimitiveList(&matManager.vFieldMzone[dField.hovered_controler][1 + swap], 4, matManager.iRectangle, 2);
		}
		if (mark & LINK_MARKER_BOTTOM_RIGHT && !(three_columns && swap == 2)) {
			pcard2 = dField.mzone[dField.hovered_controler][2 + swap];
			CheckMutual(pcard2, LINK_MARKER_TOP_LEFT);
			driver->drawVertexPrimitiveList(&matManager.vFieldMzone[dField.hovered_controler][2 + swap], 4, matManager.iRectangle, 2);
		}
		if (mark & LINK_MARKER_TOP_LEFT && !(three_columns && swap == 0)) {
			pcard2 = dField.mzone[Across(dField.hovered_sequence)][4 - swap];
			CheckMutual(pcard2, LINK_MARKER_TOP_LEFT);
			driver->drawVertexPrimitiveList(&matManager.vFieldMzone[Across(dField.hovered_sequence)][4 - swap], 4, matManager.iRectangle, 2);
		}
		if (mark & LINK_MARKER_TOP) {
			pcard2 = dField.mzone[Across(dField.hovered_sequence)][3 - swap];
			CheckMutual(pcard2, LINK_MARKER_TOP);
			driver->drawVertexPrimitiveList(&matManager.vFieldMzone[Across(dField.hovered_sequence)][3 - swap], 4, matManager.iRectangle, 2);
		}
		if (mark & LINK_MARKER_TOP_RIGHT && !(three_columns && swap == 2)) {
			pcard2 = dField.mzone[Across(dField.hovered_sequence)][2 - swap];
			CheckMutual(pcard2, LINK_MARKER_TOP_RIGHT);
			driver->drawVertexPrimitiveList(&matManager.vFieldMzone[Across(dField.hovered_sequence)][2 - swap], 4, matManager.iRectangle, 2);
		}
	}
}
void Game::DrawCards() {
	for(auto& pcard : dField.overlay_cards)
		DrawCard(pcard);
	for(int p = 0; p < Sides(); ++p) {
		for(auto& pcard : dField.mzone[p])
			if(pcard)
				DrawCard(pcard);
		for(auto& pcard : dField.szone[p])
			if(pcard)
				DrawCard(pcard);
		for(auto& pcard : dField.deck[p])
			if(ClientField::IsPileCardShown(pcard))
				DrawCard(pcard);
		for(auto& pcard : dField.hand[p])
			if(dField.IsHandCardShown(pcard))
				DrawCard(pcard);
		for(auto& pcard : dField.grave[p])
			DrawCard(pcard);
		for(auto& pcard : dField.remove[p])
			DrawCard(pcard);
		for(auto& pcard : dField.extra[p])
			if(ClientField::IsPileCardShown(pcard))
				DrawCard(pcard);
		if(dField.skills[p])
			DrawCard(dField.skills[p]);
	}
}
void Game::DrawCard(ClientCard* pcard) {
	if(pcard->aniFrame > 0) {
		uint32_t movetime = std::min<uint32_t>(delta_time, pcard->aniFrame);
		if(pcard->is_moving) {
			pcard->curPos += (pcard->dPos * movetime);
			pcard->curRot += (pcard->dRot * movetime);
			pcard->mTransform.setTranslation(pcard->curPos);
			pcard->mTransform.setRotationRadians(pcard->curRot);
		}
		if(pcard->is_fading)
			pcard->curAlpha += pcard->dAlpha * movetime;
		pcard->aniFrame -= movetime;
		if(pcard->aniFrame <= 0) {
			pcard->aniFrame = 0;
			pcard->is_moving = false;
			pcard->is_fading = false;
			if(std::exchange(pcard->refresh_on_stop, false))
				pcard->UpdateDrawCoordinates(true);
		}
	}
	matManager.mCard.AmbientColor = 0xffffffff;
	matManager.mCard.DiffuseColor = ((int)std::round(pcard->curAlpha) << 24) | 0xffffff;
	driver->setTransform(irr::video::ETS_WORLD, pcard->mTransform);
	auto m22 = pcard->mTransform(2, 2);
	if(m22 > -0.99 || pcard->is_moving) {
		matManager.mCard.setTexture(0, imageManager.GetTextureCard(pcard->code, imgType::ART));
		driver->setMaterial(matManager.mCard);
		driver->drawVertexPrimitiveList(matManager.vCardFront, 4, matManager.iRectangle, 2);
	}
	if(m22 < 0.99 || pcard->is_moving) {
		auto txt = imageManager.GetTextureCard(pcard->cover, imgType::COVER);
		if(txt == imageManager.tCover[0]) {
			matManager.mCard.setTexture(0, imageManager.tCover[pcard->controler ? 1 : 0]);
		} else {
			matManager.mCard.setTexture(0, imageManager.GetTextureCard(pcard->cover, imgType::COVER));
		}
		driver->setMaterial(matManager.mCard);
		driver->drawVertexPrimitiveList(matManager.vCardBack, 4, matManager.iRectangle, 2);
	}
	if(ClientField::IsTeamPlay() && pcard->duelist < 3 && (pcard->location & (LOCATION_HAND | LOCATION_DECK | LOCATION_EXTRA))) {
		// Team play: whose hand/Deck/Extra Deck the card is in (red = duelist 1, blue = duelist 2)
		const bool front = (pcard->location == LOCATION_HAND && pcard->code) || (pcard->position & POS_FACEUP);
		DrawSelectionLine(front ? matManager.vCardOutline : matManager.vCardOutliner, false, 2, irr::video::SColor(ClientField::TeamColor(pcard->duelist)));
	}
	if(pcard->is_selectable && (pcard->location & 0xe)) {
		irr::video::SColor outline_color = skin::DUELFIELD_SELECTABLE_CARD_OUTLINE_VAL;
		if((pcard->location == LOCATION_HAND && pcard->code) || ((pcard->location & 0xc) && (pcard->position & POS_FACEUP)))
			DrawSelectionLine(matManager.vCardOutline, !pcard->is_selected, 2, outline_color);
		else
			DrawSelectionLine(matManager.vCardOutliner, !pcard->is_selected, 2, outline_color);
	}
	if(pcard->is_highlighting) {
		irr::video::SColor outline_color = skin::DUELFIELD_HIGHLIGHTING_CARD_OUTLINE_VAL;
		if((pcard->location == LOCATION_HAND && pcard->code) || ((pcard->location & 0xc) && (pcard->position & POS_FACEUP)))
			DrawSelectionLine(matManager.vCardOutline, true, 2, outline_color);
		else
			DrawSelectionLine(matManager.vCardOutliner, true, 2, outline_color);
	}
	if(pcard->is_showequip) {
		matManager.mTexture.setTexture(0, imageManager.tEquip);
		driver->setMaterial(matManager.mTexture);
		driver->drawVertexPrimitiveList(matManager.vSymbol, 4, matManager.iRectangle, 2);
	} else if(pcard->is_showtarget) {
		matManager.mTexture.setTexture(0, imageManager.tTarget);
		driver->setMaterial(matManager.mTexture);
		driver->drawVertexPrimitiveList(matManager.vSymbol, 4, matManager.iRectangle, 2);
	} else if(pcard->is_showchaintarget) {
		matManager.mTexture.setTexture(0, imageManager.tChainTarget);
		driver->setMaterial(matManager.mTexture);
		driver->drawVertexPrimitiveList(matManager.vSymbol, 4, matManager.iRectangle, 2);
	} else if((pcard->status & (STATUS_DISABLED | STATUS_FORBIDDEN))
		&& (pcard->location & LOCATION_ONFIELD) && (pcard->position & POS_FACEUP)) {
		matManager.mTexture.setTexture(0, imageManager.tNegated);
		driver->setMaterial(matManager.mTexture);
		driver->drawVertexPrimitiveList(matManager.vNegate, 4, matManager.iRectangle, 2);
	}
	if(!pcard->is_moving && (pcard->location & (LOCATION_MZONE | LOCATION_HAND)) && dField.IsTeamLocked(pcard)) {
		// Team play: this card's duelist is under a restriction (hover the card to read it)
		matManager.mTexture.setTexture(0, imageManager.GetTeamLockIcon());
		driver->setMaterial(matManager.mTexture);
		driver->drawVertexPrimitiveList(matManager.vTeamLock, 4, matManager.iRectangle, 2);
	}
	if(pcard->is_moving)
		return;
	if(pcard->cmdFlag & COMMAND_ATTACK) {
		matManager.mTexture.setTexture(0, imageManager.tAttack);
		driver->setMaterial(matManager.mTexture);
		irr::core::matrix4 atk;
		atk.setTranslation(pcard->curPos + SideOffset(pcard->controler, 0, -(atkdy / 4.0f + 0.35f), 0.05f));
		atk.setRotationRadians(irr::core::vector3df(0, 0, SideAngle(pcard->controler)));
		driver->setTransform(irr::video::ETS_WORLD, atk);
		driver->drawVertexPrimitiveList(matManager.vSymbol, 4, matManager.iRectangle, 2);
	}
}
void Game::DrawMisc() {
	const float twoPI = 2.0f * irr::core::PI;
	static float act_rot = 0.0f;
	//pre expanded version of setRotationRadians, we're only setting the z value, saves computations
	auto SetZRotation = [](irr::core::matrix4& mat) {
		mat[2] = mat[6] = mat[8] = mat[9] = 0;
		mat[10] = 1;
		const auto _cos = std::cos(act_rot);
		const auto _sin = std::sin(act_rot);
		mat[0] = mat[5] = _cos;
		mat[1] = _sin;
		mat[4] = -_sin;
	};
	irr::core::matrix4 im, ic, it;
	act_rot += (1.2f / 1000.0f) * delta_time;
	if(act_rot >= twoPI) {
		act_rot -= twoPI;
		//double branch to account for random instances where the value increases too much
		if(act_rot >= twoPI) {
			act_rot = fmod(act_rot, twoPI);
		}
	}
	SetZRotation(im);
	matManager.mTexture.setTexture(0, imageManager.tAct);
	driver->setMaterial(matManager.mTexture);

	auto drawact = [this, &im](const Materials::QuadVertex vertex, float zval) {
		im.setTranslation(irr::core::vector3df((vertex[0].Pos.X + vertex[3].Pos.X) / 2,
			(vertex[0].Pos.Y + vertex[3].Pos.Y) / 2, zval));
		driver->setTransform(irr::video::ETS_WORLD, im);
		driver->drawVertexPrimitiveList(matManager.vActivate, 4, matManager.iRectangle, 2);
	};

	for(int p = 0; p < Sides(); p++) {
		if(ClientField::IsTeamPlay()) {
			// One pile per team is drawn; it glows if any teammate's pile has something to use
			const auto board = ClientField::BoardDuelist(p);
			if(dField.deck_act[p])
				drawact(matManager.getDeck()[p], ClientField::TeamPileCount(dField.deck[p], board) * 0.01f + 0.02f);
			if(dField.extra_act[p])
				drawact(matManager.getExtra()[p], ClientField::TeamPileCount(dField.extra[p], board) * 0.01f + 0.02f);
			// the GY and banished zones are shared: unchanged
			if(dField.grave_act[p])
				drawact(matManager.getGrave()[p], dField.grave[p].size() * 0.01f + 0.02f);
			if(dField.remove_act[p])
				drawact(matManager.getRemove()[p], dField.remove[p].size() * 0.01f + 0.02f);
		} else {
		if(dField.deck_act[p])
			drawact(matManager.getDeck()[p], dField.deck[p].size() * 0.01f + 0.02f);
		if(dField.grave_act[p])
			drawact(matManager.getGrave()[p], dField.grave[p].size() * 0.01f + 0.02f);
		if(dField.remove_act[p])
			drawact(matManager.getRemove()[p], dField.remove[p].size() * 0.01f + 0.02f);
		if(dField.extra_act[p])
			drawact(matManager.getExtra()[p], dField.extra[p].size() * 0.01f + 0.02f);
		}
		if(dField.pzone_act[p])
			drawact(matManager.getSzone()[p][dInfo.GetPzoneIndex(0)], 0.03f);
	}

	if(dField.conti_act) {
		im.setTranslation(irr::core::vector3df((matManager.getContiAct()[0].X + matManager.getContiAct()[1].X) / 2,
			(matManager.getContiAct()[0].Y + matManager.getContiAct()[2].Y) / 2, 0.03f));
		driver->setTransform(irr::video::ETS_WORLD, im);
		driver->drawVertexPrimitiveList(matManager.vActivate, 4, matManager.iRectangle, 2);
	}

	matManager.mTRTexture.AmbientColor = skin::DUELFIELD_CHAIN_COLOR_VAL;
	auto setCoords = [&](size_t i) {
		const auto div = i / 5;
		const auto mod = i % 5;
		matManager.vChainNum[0].TCoords = irr::core::vector2df(0.19375f * mod, 0.2421875f * div);
		matManager.vChainNum[1].TCoords = irr::core::vector2df(0.19375f * (mod + 1), 0.2421875f * div);
		matManager.vChainNum[2].TCoords = irr::core::vector2df(0.19375f * mod, 0.2421875f * (div + 1));
		matManager.vChainNum[3].TCoords = irr::core::vector2df(0.19375f * (mod + 1), 0.2421875f * (div + 1));
	};
	for(size_t i = 0; i < dField.chains.size(); ++i) {
		const auto& chain = dField.chains[i];
		if(chain.solved)
			break;
		matManager.mTRTexture.setTexture(0, imageManager.tChain);
		SetZRotation(ic);
		ic.setTranslation(chain.chain_pos);
		driver->setMaterial(matManager.mTRTexture);
		driver->setTransform(irr::video::ETS_WORLD, ic);
		driver->drawVertexPrimitiveList(matManager.vSymbol, 4, matManager.iRectangle, 2);
		it.setScale(0.6f);
		it.setTranslation(chain.chain_pos);
		matManager.mTRTexture.setTexture(0, imageManager.tNumber);
		setCoords(i);
		driver->setMaterial(matManager.mTRTexture);
		driver->setTransform(irr::video::ETS_WORLD, it);
		driver->drawVertexPrimitiveList(matManager.vChainNum, 4, matManager.iRectangle, 2);
	}
	if(lpframe > 0 && delta_frames) {
		dInfo.lp[lpplayer] -= lpd * delta_frames;
		dInfo.strLP[lpplayer] = epro::to_wstring(std::max(0, dInfo.lp[lpplayer]));
		lpcalpha -= 0x19 * delta_frames;
		lpframe -= delta_frames;
	}
	//lp bar
	if(dInfo.IsMulti())
		DrawTeamPanels();
	else {
	const auto& self = dInfo.isTeam1 ? dInfo.selfnames : dInfo.opponames;
	const auto& oppo = dInfo.isTeam1 ? dInfo.opponames : dInfo.selfnames;
	const auto lpframe_pos = ((dInfo.turn % 2 && dInfo.isFirst) || (!(dInfo.turn % 2) && !dInfo.isFirst)) ?
						Resize(327, 8, 630, 51 + static_cast<irr::s32>(23 * (self.size() - 1))) :
						Resize(689, 8, 991, 51 + static_cast<irr::s32>(23 * (oppo.size() - 1)));
	driver->draw2DRectangle(skin::DUELFIELD_TURNPLAYER_COLOR_VAL, lpframe_pos);
	driver->draw2DRectangleOutline(lpframe_pos, skin::DUELFIELD_TURNPLAYER_OUTLINE_COLOR_VAL);
	driver->draw2DImage(imageManager.tLPFrame, Resize(330, 10, 629, 30), irr::core::recti(0, 0, 200, 20), 0, 0, true);
	driver->draw2DImage(imageManager.tLPFrame, Resize(691, 10, 990, 30), irr::core::recti(0, 0, 200, 20), 0, 0, true);

#define SKCOLOR(what) skin::LPBAR_##what##_VAL
#define RECTCOLOR(what) SKCOLOR(what##_TOP_LEFT), SKCOLOR(what##_TOP_RIGHT), SKCOLOR(what##_BOTTOM_LEFT), SKCOLOR(what##_BOTTOM_RIGHT)
#define	DRAWRECT(rect_pos,what,clip) do { driver->draw2DRectangleClip(rect_pos, RECTCOLOR(what),nullptr,clip); } while(0)
	if(dInfo.lp[0]) {
		const auto lpbar_pos = Resize(335, 12, 625, 28);
		if(dInfo.lp[0] < dInfo.startlp) {
			auto cliprect = Resize(335, 12, 335 + 290 * (dInfo.lp[0] / static_cast<double>(dInfo.startlp)), 28);
			DRAWRECT(lpbar_pos, 1, &cliprect);
		} else {
			DRAWRECT(lpbar_pos, 1, nullptr);
		}
	}
	if(dInfo.lp[1] > 0) {
		const auto lpbar_pos = Resize(696, 12, 986, 28);
		if(dInfo.lp[1] < dInfo.startlp) {
			auto cliprect = Resize(986 - 290 * (dInfo.lp[1] / static_cast<double>(dInfo.startlp)), 12, 986, 28);
			DRAWRECT(lpbar_pos, 2, &cliprect);
		} else {
			DRAWRECT(lpbar_pos, 2, nullptr);
		}
	}

	if(lpcstring.size()) {
		if(lpplayer == 0)
			DrawShadowText(lpcFont, lpcstring, Resize(400, 470, 920, 520), Resize(0, 2, 2, 0), (lpcalpha << 24) | lpccolor, (lpcalpha << 24) | 0x00ffffff, true);
		else
			DrawShadowText(lpcFont, lpcstring, Resize(400, 160, 920, 210), Resize(0, 2, 2, 0), (lpcalpha << 24) | lpccolor, (lpcalpha << 24) | 0x00ffffff, true);
	}

#undef SKCOLOR
#define SKCOLOR(what) skin::TIMEBAR_##what##_VAL

	if(!dInfo.isReplay && !dInfo.isSingleMode && !dInfo.IsObserver() && dInfo.time_limit) {
		auto rectpos = Resize(525, 34, 625, 44);
		auto cliprect = Resize(525, 34, 525 + dInfo.time_left[0] * 100 / dInfo.time_limit, 44);
		DRAWRECT(rectpos, 1, &cliprect);
		driver->draw2DRectangleOutline(rectpos, skin::TIMEBAR_1_OUTLINE_VAL);
		rectpos = Resize(695, 34, 795, 44);
		cliprect = Resize(795 - dInfo.time_left[1] * 100 / dInfo.time_limit, 34, 795, 44);
		DRAWRECT(rectpos, 2, &cliprect);
		driver->draw2DRectangleOutline(rectpos, skin::TIMEBAR_2_OUTLINE_VAL);
	}

	DrawShadowText(numFont, dInfo.strLP[0], Resize(330, 11, 629, 29), Resize(0, 1, 2, 0), skin::DUELFIELD_LP_1_VAL, 0xff000000, true, true);
	DrawShadowText(numFont, dInfo.strLP[1], Resize(691, 11, 990, 29), Resize(0, 1, 2, 0), skin::DUELFIELD_LP_2_VAL, 0xff000000, true, true);

	irr::core::recti p1size = Resize(335, 31, 629, 50);
	irr::core::recti p2size = Resize(986, 31, 986, 50);
	{
		int i = 0;
		for (const auto& player : self) {
			if (i++ == dInfo.current_player[0])
				textFont->drawustring(player, p1size, 0xffffffff, false, false, 0);
			else
				textFont->drawustring(player, p1size, 0xff808080, false, false, 0);
			p1size += irr::core::vector2di{ 0, p1size.getHeight() + ResizeY(4) };
		}
		i = 0;
		const auto basecorner = p2size.UpperLeftCorner.X;
		for (const auto& player : oppo) {
			const irr::core::ustring utext(player);
			auto cld = textFont->getDimensionustring(utext);
			p2size.UpperLeftCorner.X = basecorner - cld.Width;
			if (i++ == dInfo.current_player[1])
				textFont->drawustring(utext, p2size, 0xffffffff, false, false, 0);
			else
				textFont->drawustring(utext, p2size, 0xff808080, false, false, 0);
			p2size += irr::core::vector2di{ 0, p2size.getHeight() + ResizeY(4) };
		}
	}
	}
	/*driver->draw2DRectangle(Resize(632, 10, 688, 30), 0x00000000, 0x00000000, 0xffffffff, 0xffffffff);
	driver->draw2DRectangle(Resize(632, 30, 688, 50), 0xffffffff, 0xffffffff, 0x00000000, 0x00000000);*/
	// With four teams the free middle of the board, as a hand is at the top
	DrawShadowText(lpcFont, gDataManager->GetNumString(dInfo.turn), Sides() == 4 ? Resize(638, 302, 688, 337) : Resize(635, 5, 685, 40), Resize(0, 0, 2, 0), skin::DUELFIELD_TURN_COUNT_VAL, 0x80000000, true);
#undef DRAWRECT
#undef LPCOLOR
#undef SKCOLOR

	ClientCard* pcard;
	const size_t pzones[]{ dInfo.GetPzoneIndex(0), dInfo.GetPzoneIndex(1) };
	for (int p = 0; p < Sides(); ++p) {
		for (size_t i = 0; i < 7; ++i) {
			pcard = dField.mzone[p][i];
			if (pcard && pcard->code != 0 && (p == 0 || (pcard->position & POS_FACEUP)))
				DrawStatus(pcard);
		}
		// Draw pendulum scales
		for (const auto pzone : pzones) {
			pcard = dField.szone[p][pzone];
			if (pcard && (pcard->type & TYPE_PENDULUM) && !pcard->equipTarget)
				DrawPendScale(pcard);
		}
		if(ClientField::IsTeamPlay()) {
			// Every duelist's count on the team's one pile
			if(dField.extra[p].size())
				DrawStackIndicator(ClientField::TeamPileLabel(dField.extra[p]), matManager.getExtra()[p], (p != 0));
			if(dField.deck[p].size())
				DrawStackIndicator(ClientField::TeamPileLabel(dField.deck[p]), matManager.getDeck()[p], (p != 0));
		} else {
		if (dField.extra[p].size()) {
			const auto str = (dField.extra_p_count[p]) ? epro::format(L"{}({})", dField.extra[p].size(), dField.extra_p_count[p]) : epro::format(L"{}", dField.extra[p].size());
			DrawStackIndicator(str, matManager.getExtra()[p], (p != 0));
		}
		if (dField.deck[p].size())
			DrawStackIndicator(gDataManager->GetNumString(dField.deck[p].size()), matManager.getDeck()[p], (p != 0));
		}
		if (dField.grave[p].size())
			DrawStackIndicator(gDataManager->GetNumString(dField.grave[p].size()), matManager.getGrave()[p], (p != 0));
		if (dField.remove[p].size())
			DrawStackIndicator(gDataManager->GetNumString(dField.remove[p].size()), matManager.getRemove()[p], (p != 0));
	}
}
/*
Draws the stats of a card based on its relative position
*/
void Game::DrawStatus(ClientCard* pcard) {
	auto getcoords = [collisionmanager=device->getSceneManager()->getSceneCollisionManager()](const irr::core::vector3df& pos3d) {
		return collisionmanager->getScreenCoordinatesFrom3DPosition(pos3d);
	};
	int x1, y1, x2, y2;
	if (pcard->controler == 0 || dInfo.IsMulti()) {
		auto coords = getcoords({ pcard->curPos.X, (0.39f + pcard->curPos.Y), pcard->curPos.Z });
		x1 = coords.X;
		y1 = coords.Y;
		coords = getcoords({ (pcard->curPos.X - 0.48f), (pcard->curPos.Y - 0.66f), pcard->curPos.Z });
		x2 = coords.X;
		y2 = coords.Y;
	} else {
		auto coords = getcoords({ pcard->curPos.X, (pcard->curPos.Y - 0.66f), pcard->curPos.Z });
		x1 = coords.X;
		y1 = coords.Y;
		coords = getcoords({ (pcard->curPos.X - 0.48f), (0.39f + pcard->curPos.Y), pcard->curPos.Z });
		x2 = coords.X;
		y2 = coords.Y;
	}

	auto GetAtkColor = [&pcard] {
		if(pcard->attack > pcard->base_attack)
			return skin::DUELFIELD_HIGHER_CARD_ATK_VAL;
		if(pcard->attack < pcard->base_attack)
			return skin::DUELFIELD_LOWER_CARD_ATK_VAL;
		return skin::DUELFIELD_UNCHANGED_CARD_ATK_VAL;
	};

	auto GetDefColor = [&pcard] {
		if(pcard->defense > pcard->base_defense)
			return skin::DUELFIELD_HIGHER_CARD_DEF_VAL;
		if(pcard->defense < pcard->base_defense)
			return skin::DUELFIELD_LOWER_CARD_DEF_VAL;
		return skin::DUELFIELD_UNCHANGED_CARD_DEF_VAL;
	};

	auto GetLevelColor = [&pcard] {
		if(pcard->type & TYPE_TUNER)
			return skin::DUELFIELD_CARD_TUNER_LEVEL_VAL;
		return skin::DUELFIELD_CARD_LEVEL_VAL;
	};

	const auto atk = adFont->getDimensionustring(pcard->atkstring);

	const auto slash = adFont->getDimensionustring(L"/");
	const auto half_slash_width = static_cast<int>(std::floor(slash.Width / 2));

	const auto padding_1111 = Resize(1, 1, 1, 1);
	const auto padding_1011 = Resize(1, 0, 1, 1);

	if(pcard->type & TYPE_LINK) {
		DrawShadowText(adFont, pcard->atkstring, irr::core::recti(x1 - std::floor(atk.Width / 2), y1, x1 + std::floor(atk.Width / 2), y1 + 1),
					   padding_1111, GetAtkColor(), 0xff000000, true);
	} else {
		DrawShadowText(adFont, L"/", irr::core::recti(x1 - half_slash_width, y1, x1 + half_slash_width, y1 + 1), padding_1111, 0xffffffff, 0xff000000, true);
		DrawShadowText(adFont, pcard->atkstring, irr::core::recti(x1 - half_slash_width - atk.Width - slash.Width, y1, x1 - half_slash_width, y1 + 1),
					   padding_1111, GetAtkColor(), 0xff000000);
		DrawShadowText(adFont, pcard->defstring, irr::core::recti(x1 + half_slash_width + slash.Width, y1, x1 - half_slash_width, y1 + 1),
					   padding_1111, GetDefColor(), 0xff000000);
	}

	if (pcard->level != 0 && pcard->rank != 0) {
		DrawShadowText(adFont, L"/", irr::core::recti(x2 - half_slash_width, y2, x2 + half_slash_width, y2 + 1), padding_1111, 0xffffffff, 0xff000000, true);
		DrawShadowText(adFont, pcard->lvstring, irr::core::recti(x2 - half_slash_width - atk.Width - slash.Width, y2, x2 - half_slash_width, y2 + 1),
					   padding_1111, GetLevelColor(), 0xff000000);
		DrawShadowText(adFont, pcard->rkstring, irr::core::recti(x2 + half_slash_width + slash.Width, y2, x2 - half_slash_width, y2 + 1),
					   padding_1111, skin::DUELFIELD_CARD_RANK_VAL, 0xff000000);
	}
	else if (pcard->rank != 0)
		DrawShadowText(adFont, pcard->rkstring, irr::core::recti(x2, y2, x2 + 1, y2 + 1), padding_1011, skin::DUELFIELD_CARD_RANK_VAL, 0xff000000);
	else if (pcard->level != 0)
		DrawShadowText(adFont, pcard->lvstring, irr::core::recti(x2, y2, x2 + 1, y2 + 1), padding_1011, GetLevelColor(), 0xff000000);
	else if (pcard->link != 0)
		DrawShadowText(adFont, pcard->linkstring, irr::core::recti(x2, y2, x2 + 1, y2 + 1), padding_1011, skin::DUELFIELD_CARD_LINK_VAL, 0xff000000);
}
/*
Draws the pendulum scale value of a card in the pendulum zone based on its relative position
*/
void Game::DrawPendScale(ClientCard* pcard) {
	int swap = (pcard->sequence > 1 && pcard->sequence != 6) ? 1 : 0;
	float x0, y0, reverse = (pcard->controler == 0) ? 1.0f : -1.0f;
	std::wstring scale;
	if(dInfo.IsMulti()) {
		const auto center = device->getSceneManager()->getSceneCollisionManager()->getScreenCoordinatesFrom3DPosition(
			pcard->curPos + SideOffset(pcard->controler, swap ? -0.35f : 0.35f, -0.5f));
		DrawShadowText(adFont, swap ? pcard->rscstring : pcard->lscstring, irr::core::recti(center.X - 12, center.Y - 8, center.X + 12, center.Y + 8),
					   Resize(1, 1, 1, 1), skin::DUELFIELD_CARD_PSCALE_VAL, 0xff000000, true, true);
		return;
	}
	if (swap) {
		x0 = pcard->curPos.X - 0.35f * reverse;
		scale = pcard->rscstring;
	} else {
		x0 = pcard->curPos.X + 0.35f * reverse;
		scale = pcard->lscstring;
	}
	if (pcard->controler == 0) {
		swap = 1 - swap;
		y0 = pcard->curPos.Y - 0.56f;
	} else
		y0 = pcard->curPos.Y + 0.29f;
	auto coords = device->getSceneManager()->getSceneCollisionManager()->getScreenCoordinatesFrom3DPosition({ x0, y0, pcard->curPos.Z });
	DrawShadowText(adFont, scale, irr::core::recti(coords.X - (12 * swap), coords.Y, coords.X + (12 * (1 - swap)), coords.Y - 800),
				   Resize(1, 1, 1, 1), skin::DUELFIELD_CARD_PSCALE_VAL, 0xff000000, true);
}
/*
Draws the text in the middle of the bottom side of the zone
*/
void Game::DrawStackIndicator(epro::wstringview text, const Materials::QuadVertex v, bool opponent) {
	const irr::core::ustring utext(text);
	const auto dim = textFont->getDimensionustring(utext) / 2;
	//int width = dim.Width / 2, height = dim.Height / 2;
	float x0 = (v[0].Pos.X + v[1].Pos.X) / 2.0f;
	float y0 = (opponent) ? v[0].Pos.Y : v[2].Pos.Y;
	if(dInfo.IsMulti()) { // on the edge nearest to the pile's team
		x0 = (v[2].Pos.X + v[3].Pos.X) / 2.0f;
		y0 = (v[2].Pos.Y + v[3].Pos.Y) / 2.0f;
		if(Sides() == 4 && std::abs(v[2].Pos.X - v[3].Pos.X) < 0.1f) // on its side: further in, clear of the phase buttons
			x0 = v[0].Pos.X;
	}
	auto coords = device->getSceneManager()->getSceneCollisionManager()->getScreenCoordinatesFrom3DPosition({ x0, y0, 0 });
	DrawShadowText(numFont, utext, irr::core::recti(coords.X - dim.Width, coords.Y - dim.Height, coords.X + dim.Width, coords.Y + dim.Height),
				   Resize(0, 1, 0, 1), skin::DUELFIELD_STACK_VAL, 0xff000000);
}
void Game::DrawGUI() {
	if(imageLoading.size()) {
		for(auto mit = imageLoading.begin(); mit != imageLoading.end();) {
			int check = 0;
			mit->first->setImage(imageManager.GetTextureCard(mit->second, imgType::ART, false, false, &check));
			if(check != 2)
				mit = imageLoading.erase(mit);
			else
				++mit;
		}
	}
	imageManager.RefreshCachedTextures();
	for(auto fit = fadingList.begin(); fit != fadingList.end();) {
		auto fthis = fit;
		FadingUnit& fu = *fthis;
		if(fu.fadingFrame != 0.0f) {
			fit++;
			float movetime = std::min(fu.fadingFrame, (float)delta_time);
			fu.guiFading->setVisible(true);
			if(fu.isFadein) {
				if(fu.fadingFrame > (int)(5.0f * 1000.0f / 60.0f)) {
					fu.fadingUL.X -= fu.fadingDest.X * movetime;
					fu.fadingLR.X += fu.fadingDest.X * movetime;
					fu.fadingFrame -= movetime;
					if(!fu.fadingFrame)
						fu.fadingFrame += 0.0001f;
					fu.guiFading->setRelativePosition(irr::core::recti(fu.fadingUL, fu.fadingLR));
				} else {
					fu.fadingUL.Y -= fu.fadingDest.Y * movetime;
					fu.fadingLR.Y += fu.fadingDest.Y * movetime;
					fu.fadingFrame -= movetime;
					if(!fu.fadingFrame) {
						fu.guiFading->setRelativePosition(fu.fadingSize);
						if(fu.guiFading == wPosSelect) {
							btnPSAU->setDrawImage(true);
							btnPSAD->setDrawImage(true);
							btnPSDU->setDrawImage(true);
							btnPSDD->setDrawImage(true);
						}
						if(fu.guiFading == wCardSelect) {
							for(int i = 0; i < 5; ++i)
								btnCardSelect[i]->setDrawImage(true);
						}
						if(fu.guiFading == wCardDisplay) {
							for(int i = 0; i < 5; ++i)
								btnCardDisplay[i]->setDrawImage(true);
						}
					} else
						fu.guiFading->setRelativePosition(irr::core::recti(fu.fadingUL, fu.fadingLR));
				}
			} else {
				if(fu.fadingFrame > (5.0f * 1000.0f / 60.0f)) {
					fu.fadingUL.Y += fu.fadingDest.Y * movetime;
					fu.fadingLR.Y -= fu.fadingDest.Y * movetime;
					fu.fadingFrame -= movetime;
					if(!fu.fadingFrame)
						fu.fadingFrame += 0.0001f;
					fu.guiFading->setRelativePosition(irr::core::recti(fu.fadingUL, fu.fadingLR));
				} else {
					fu.fadingUL.X += fu.fadingDest.X * movetime;
					fu.fadingLR.X -= fu.fadingDest.X * movetime;
					fu.fadingFrame -= movetime;
					if(!fu.fadingFrame) {
						fu.guiFading->setVisible(false);
						fu.guiFading->setRelativePosition(fu.fadingSize);
						if(fu.guiFading == wPosSelect) {
							btnPSAU->setDrawImage(true);
							btnPSAD->setDrawImage(true);
							btnPSDU->setDrawImage(true);
							btnPSDD->setDrawImage(true);
						}
						if(fu.guiFading == wCardSelect) {
							for(int i = 0; i < 5; ++i)
								btnCardSelect[i]->setDrawImage(true);
						}
						if(fu.guiFading == wCardDisplay) {
							for(int i = 0; i < 5; ++i)
								btnCardDisplay[i]->setDrawImage(true);
						}
					} else
						fu.guiFading->setRelativePosition(irr::core::recti(fu.fadingUL, fu.fadingLR));
				}
				if(fu.signalAction && !fu.fadingFrame) {
					DuelClient::SendResponse();
					fu.signalAction = false;
				}
			}
		} else if(fu.autoFadeoutFrame) {
			fit++;
			uint32_t movetime = std::min<uint32_t>(delta_time, fu.autoFadeoutFrame);
			fu.autoFadeoutFrame -= movetime;
			fu.guiFading->setEnabled(fu.wasEnabled);
			if(!fu.autoFadeoutFrame)
				HideElement(fu.guiFading);
		} else {
			fu.guiFading->setEnabled(fu.wasEnabled);
			if(fu.wasEnabled){
				const auto prevfocused = env->getFocus();
				env->setFocus(fu.guiFading);
				if(prevfocused && (prevfocused->getType() == irr::gui::EGUIET_EDIT_BOX))
					env->setFocus(prevfocused);
			}
			fu.guiFading->setRelativePosition(fu.fadingSize);
			fit = fadingList.erase(fthis);
		}
	}
	env->drawAll();
}
void Game::DrawSpec() {
	const auto drawrect2 = ResizeWin(574, 150, 574 + CARD_IMG_WIDTH, 150 + CARD_IMG_HEIGHT);
	if(showcard) {
		switch(showcard) {
		case 1: {
			auto cardtxt = imageManager.GetTextureCard(showcardcode, imgType::ART);
			auto cardrect = irr::core::rect<irr::s32>(irr::core::vector2di(0, 0), irr::core::dimension2di(cardtxt->getOriginalSize()));
			driver->draw2DImage(cardtxt, drawrect2, cardrect);
			driver->draw2DImage(imageManager.tMask, ResizeWin(574, 150, 574 + (showcarddif > CARD_IMG_WIDTH ? CARD_IMG_WIDTH : showcarddif), 404),
								Scale<irr::s32>(CARD_IMG_HEIGHT - showcarddif, 0, CARD_IMG_HEIGHT - (showcarddif > CARD_IMG_WIDTH ? showcarddif - CARD_IMG_WIDTH : 0), CARD_IMG_HEIGHT), 0, 0, true);
			showcarddif += (900.0f / 1000.0f) * (float)delta_time;
			if(std::round(showcarddif) >= CARD_IMG_HEIGHT) {
				showcard = 2;
				showcarddif = 0;
			}
			break;
		}
		case 2: {
			auto cardtxt = imageManager.GetTextureCard(showcardcode, imgType::ART);
			auto cardrect = irr::core::rect<irr::s32>(irr::core::vector2di(0, 0), irr::core::dimension2di(cardtxt->getOriginalSize()));
			driver->draw2DImage(cardtxt, drawrect2, cardrect);
			driver->draw2DImage(imageManager.tMask, ResizeWin(574 + showcarddif, 150, 751, 404), Scale(0, 0, CARD_IMG_WIDTH - showcarddif, 254), 0, 0, true);
			showcarddif += (900.0f / 1000.0f) * (float)delta_time;
			if(showcarddif >= CARD_IMG_WIDTH) {
				showcard = 0;
			}
			break;
		}
		case 3: {
			auto cardtxt = imageManager.GetTextureCard(showcardcode, imgType::ART);
			auto cardrect = irr::core::rect<irr::s32>(irr::core::vector2di(0, 0), irr::core::dimension2di(cardtxt->getOriginalSize()));
			driver->draw2DImage(cardtxt, drawrect2, cardrect);
			driver->draw2DImage(imageManager.tNegated, ResizeWin(536 + showcarddif, 141 + showcarddif, 793 - showcarddif, 397 - showcarddif), Scale(0, 0, 128, 128), 0, 0, true);
			if(showcarddif < 64)
				showcarddif += (240.0f / 1000.0f) * (float)delta_time;
			break;
		}
		case 4: {
			auto cardtxt = imageManager.GetTextureCard(showcardcode, imgType::ART);
			auto cardrect = irr::core::rect<irr::s32>(irr::core::vector2di(0, 0), irr::core::dimension2di(cardtxt->getOriginalSize()));
			matManager.c2d[0] = ((int)std::round(showcarddif) << 24) | 0xffffff;
			matManager.c2d[1] = ((int)std::round(showcarddif) << 24) | 0xffffff;
			matManager.c2d[2] = ((int)std::round(showcarddif) << 24) | 0xffffff;
			matManager.c2d[3] = ((int)std::round(showcarddif) << 24) | 0xffffff;
			driver->draw2DImage(cardtxt, drawrect2, cardrect, 0, matManager.c2d, true);
			if(showcarddif < 255)
				showcarddif += (1020.0f / 1000.0f) * (float)delta_time;
			break;
		}
		case 5: {
			auto cardtxt = imageManager.GetTextureCard(showcardcode, imgType::ART);
			auto cardrect = irr::core::rect<irr::s32>(irr::core::vector2di(0, 0), irr::core::dimension2di(cardtxt->getOriginalSize()));
			matManager.c2d[0] = ((int)std::round(showcarddif) << 25) | 0xffffff;
			matManager.c2d[1] = ((int)std::round(showcarddif) << 25) | 0xffffff;
			matManager.c2d[2] = ((int)std::round(showcarddif) << 25) | 0xffffff;
			matManager.c2d[3] = ((int)std::round(showcarddif) << 25) | 0xffffff;
			auto rect = ResizeWin(662 - showcarddif * (CARD_IMG_WIDTH_F / CARD_IMG_HEIGHT_F), 277 - showcarddif, 662 + showcarddif * (CARD_IMG_WIDTH_F / CARD_IMG_HEIGHT_F), 277 + showcarddif);
			driver->draw2DImage(cardtxt, rect, cardrect, 0, matManager.c2d, true);
			if(showcarddif < 127.0f) {
				showcarddif += (540.0f / 1000.0f) * (float)delta_time;
				if(showcarddif > 127.0f)
					showcarddif = 127.0f;
			}
			break;
		}
		case 6: {
			auto cardtxt = imageManager.GetTextureCard(showcardcode, imgType::ART);
			auto cardrect = irr::core::rect<irr::s32>(irr::core::vector2di(0, 0), irr::core::dimension2di(cardtxt->getOriginalSize()));
			driver->draw2DImage(cardtxt, drawrect2, cardrect);
			driver->draw2DImage(imageManager.tNumber, ResizeWin(536 + showcarddif, 141 + showcarddif, 793 - showcarddif, 397 - showcarddif),
								Scale(((int)std::round(showcardp) % 5) * 64, ((int)std::round(showcardp) / 5) * 64, ((int)std::round(showcardp) % 5 + 1) * 64, ((int)std::round(showcardp) / 5 + 1) * 64), 0, 0, true);
			if(showcarddif < 64)
				showcarddif += (240.0f / 1000.0f) * (float)delta_time;
			break;
		}
		case 7: {
			auto cardtxt = imageManager.GetTextureCard(showcardcode, imgType::ART);
			auto cardrect = irr::core::rect<irr::s32>(irr::core::vector2di(0, 0), irr::core::dimension2di(cardtxt->getOriginalSize()));
			irr::core::vector2di corner[4];
			float y = sin(showcarddif * irr::core::PI / 180.0f) * CARD_IMG_HEIGHT;
			auto a = ResizeWin(574 - (CARD_IMG_HEIGHT - y) * 0.3f, (150 + CARD_IMG_HEIGHT) - y, 751 + (CARD_IMG_HEIGHT - y) * 0.3f, 150 + CARD_IMG_HEIGHT);
			auto b = ResizeWin(574, 150, 574 + CARD_IMG_WIDTH, 404);
			corner[0] = a.UpperLeftCorner;
			corner[1] = irr::core::vector2di{ a.LowerRightCorner.X, a.UpperLeftCorner.Y };
			corner[2] = irr::core::vector2di{ b.UpperLeftCorner.X, b.LowerRightCorner.Y };
			corner[3] = b.LowerRightCorner;
			irr::gui::Draw2DImageQuad(driver, cardtxt, cardrect, corner);
			showcardp += (float)delta_time * 60.0f / 1000.0f;
			showcarddif += (540.0f / 1000.0f) * (float)delta_time;
			if(showcarddif >= 90)
				showcarddif = 90;
			if(showcardp >= 60) {
				showcardp = 0;
				showcarddif = 0;
			}
			break;
		}
		case 100: {
			if(showcardp < 60) {
				driver->draw2DImage(imageManager.tHand[(showcardcode >> 16) & 0x3], Resize(615, showcarddif));
				driver->draw2DImage(imageManager.tHand[showcardcode & 0x3], Resize(615, 540 - showcarddif));
				float dy = -0.333333f * showcardp + 10;
				showcardp += (float)delta_time * 60.0f / 1000.0f;
				if(showcardp < 30)
					showcarddif += (dy * 60.f / 1000.0f) * (float)delta_time;
			} else
				showcard = 0;
			break;
		}
		case 101: {
			irr::core::ustring lstr = L"";
			if(1 <= showcardcode && showcardcode <= 14) {
				lstr = gDataManager->GetSysString(1700 + showcardcode);
			}
			auto pos = lpcFont->getDimensionustring(lstr);
			if(showcardp < 10.0f) {
				int alpha = ((int)std::round(showcardp) * 25) << 24;
				DrawShadowText(lpcFont, lstr, ResizePhaseHint(661 - (9 - showcardp) * 40, 291, 960, 370, pos.Width), Resize(-1, -1, 0, 0), alpha | 0xffffff, alpha);
			} else if(showcardp < showcarddif) {
				DrawShadowText(lpcFont, lstr, ResizePhaseHint(661, 291, 960, 370, pos.Width), Resize(-1, -1, 0, 0), 0xffffffff);
				if(dInfo.vic_string.size() && (showcardcode == 1 || showcardcode == 2)) {
					auto a = (291 + pos.Height + 2);
					driver->draw2DRectangle(0xa0000000, Resize(540, a, 790, a + 20));
					DrawShadowText(guiFont, dInfo.vic_string, Resize(492, a + 1, 840, a + 20), Resize(-2, -1, 0, 0), 0xffffffff, 0xff000000, true, true);
				}
			} else if(showcardp < showcarddif + 10.0f) {
				int alpha = (int)std::round((((showcarddif + 10.0f - showcardp) * 25.0f) / 1000.0f) * (float)delta_time) << 24;
				DrawShadowText(lpcFont, lstr, ResizePhaseHint(661 + (showcardp - showcarddif) * 40, 291, 960, 370, pos.Width), Resize(-1, -1, 0, 0), alpha | 0xffffff, alpha);
			}
			showcardp += std::min(((float)delta_time * 60.0f / 1000.0f), showcarddif - showcardp);
			break;
		}
		}
	}
	if(is_attacking) {
		irr::core::matrix4 matk;
		matk.setTranslation(atk_t);
		matk.setRotationRadians(atk_r);
		driver->setTransform(irr::video::ETS_WORLD, matk);
		matManager.mATK.AmbientColor = skin::DUELFIELD_ATTACK_ARROW_VAL;
		matManager.mATK.DiffuseColor = (skin::DUELFIELD_ATTACK_ARROW_VAL.getAlpha() << 24) | 0xffffff;
		driver->setMaterial(matManager.mATK);
		driver->drawVertexPrimitiveList(&matManager.vArrow[std::min(static_cast<int>(attack_sv) * 4, 28)], 12, matManager.iArrow, 10, irr::video::EVT_STANDARD, irr::scene::EPT_TRIANGLE_STRIP);
		attack_sv += (60.0f / 1000.0f) * delta_time;
		if (static_cast<int>(attack_sv) > 9)
			attack_sv = 0.0f;
	}
	bool showChat = true;
	if(hideChat) {
		showChat = false;
		hideChatTimer = 10;
	} else if(hideChatTimer > 0) {
		showChat = false;
		hideChatTimer--;
	}
	for(int i = 0; i < 8; ++i) {
		static constexpr uint32_t chatColor[] = {0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xff8080ff, 0xffff4040, 0xffff4040,
										   0xffff4040, 0xff40ff40, 0xff4040ff, 0xff40ffff, 0xffff40ff, 0xffffff40, 0xffffffff, 0xff808080, 0xff404040};
		if(chatTiming[i] > 0.0f) {
			chatTiming[i] -= (float)delta_time * 60.0f / 1000.0f;
			if(dInfo.isStarted && i >= 5)
				continue;
			if(!showChat && i > 2)
				continue;
			int w = textFont->getDimensionustring(chatMsg[i]).Width;
			irr::core::recti chatrect = wChat->getRelativePosition();
			auto rectloc = chatrect;
			rectloc -= irr::core::vector2di(0, (i + 1) * chatrect.getHeight() + Scale(1));
			rectloc.LowerRightCorner.X = rectloc.UpperLeftCorner.X + w + Scale(4);
			auto msgloc = chatrect;
			msgloc -= irr::core::vector2di(Scale(-2), (i + 1) * chatrect.getHeight() + Scale(1));
			auto shadowloc = msgloc + irr::core::vector2di(1, 1);
			driver->draw2DRectangle(rectloc, 0xa0000000, 0xa0000000, 0xa0000000, 0xa0000000);
			textFont->drawustring(chatMsg[i], msgloc, 0xff000000, false, false);
			textFont->drawustring(chatMsg[i], shadowloc, chatColor[chatType[i]], false, false);
		}
	}
}
void Game::DrawBackImage(irr::video::ITexture* texture, bool resized, const irr::core::recti* clip) {
	static irr::video::ITexture* prevbg = nullptr;
	static irr::core::recti dest_size = { 0,0,0,0 };
	static irr::core::recti bg_size = { 0,0,0,0 };
	static bool was_scaled = false;
	if(was_scaled && !gGameConfig->scale_background) {
		was_scaled = false;
		prevbg = nullptr;
	} else if(!was_scaled && gGameConfig->scale_background) {
		was_scaled = true;
		prevbg = nullptr;
	}
	if(resized)
		prevbg = nullptr;
	if(!texture)
		return;
	if(texture != prevbg) {
		prevbg = texture;
		dest_size = Resize(0, 0, 1024, 640);
		bg_size = irr::core::recti(0, 0, texture->getOriginalSize().Width, texture->getOriginalSize().Height);
		if(!gGameConfig->scale_background) {
			irr::core::rectf dest_sizef(0, 0, dest_size.getWidth(), dest_size.getHeight());
			irr::core::rectf bg_sizef(0, 0, bg_size.getWidth(), bg_size.getHeight());
			float width = ((bg_sizef.getWidth() / bg_sizef.getHeight()) * dest_sizef.getHeight()) - dest_sizef.getWidth();
			float height = ((bg_sizef.getHeight() / bg_sizef.getWidth()) * dest_sizef.getWidth()) - dest_sizef.getHeight();
			if(width > 0) {
				int off = std::ceil(width * 0.5f);
				dest_size = irr::core::recti({ -off, 0, dest_size.getWidth() + off, dest_size.getHeight() });
			} else if(height > 0) {
				int off = std::ceil(height * 0.5f);
				dest_size = irr::core::recti({ 0, -off, dest_size.getWidth(), dest_size.getHeight() + off });
			}
		}
	}
	if(gGameConfig->accurate_bg_resize)
		imageManager.draw2DImageFilterScaled(texture, dest_size, bg_size, clip);
	else
		driver->draw2DImage(texture, dest_size, bg_size, clip);
}
void Game::ShowElement(irr::gui::IGUIElement * win, int autoframe) {
	FadingUnit fu;
	fu.fadingSize = win->getRelativePosition();
	fu.wasEnabled = win->isEnabled();
	win->setEnabled(false);
	for(auto fit = fadingList.begin(); fit != fadingList.end(); ++fit) {
		if(win == fit->guiFading) {
			if(win != wOptions) // the size of wOptions is always set by ClientField::ShowSelectOption before showing it
				fu.fadingSize = fit->fadingSize;
			fu.wasEnabled = fit->wasEnabled;
		}
	}
	irr::core::vector2di center = fu.fadingSize.getCenter();
	fu.fadingFrame = 10.0f * 1000.0f / 60.0f;
	fu.fadingDest.X = fu.fadingSize.getWidth() / fu.fadingFrame;
	fu.fadingDest.Y = (fu.fadingSize.getHeight() - 4) / fu.fadingFrame;
	fu.fadingUL = center;
	fu.fadingLR = center;
	fu.fadingUL.Y -= 2;
	fu.fadingLR.Y += 2;
	fu.guiFading = win;
	fu.isFadein = true;
	fu.autoFadeoutFrame = autoframe * 1000 / 60;
	fu.signalAction = 0;
	if(win == wPosSelect) {
		btnPSAU->setDrawImage(false);
		btnPSAD->setDrawImage(false);
		btnPSDU->setDrawImage(false);
		btnPSDD->setDrawImage(false);
	}
	if(win == wCardSelect) {
		for(int i = 0; i < 5; ++i)
			btnCardSelect[i]->setDrawImage(false);
	}
	if(win == wCardDisplay) {
		for(int i = 0; i < 5; ++i)
			btnCardDisplay[i]->setDrawImage(false);
	}
	win->setRelativePosition(Scale(center.X, center.Y, 0, 0));
	// Visible from now on, not from the next frame: whoever hides the open windows until then must find it
	win->setVisible(true);
	fadingList.push_back(fu);
}
void Game::HideElement(irr::gui::IGUIElement * win, bool set_action) {
	FadingUnit fu;
	fu.fadingSize = win->getRelativePosition();
	fu.wasEnabled = win->isEnabled();
	win->setEnabled(false);
	for(auto fit = fadingList.begin(); fit != fadingList.end(); ++fit) {
		if(win == fit->guiFading) {
			fu.fadingSize = fit->fadingSize;
			fu.wasEnabled = fit->wasEnabled;
		}
	}
	fu.fadingFrame = 10.0f * 1000.0f / 60.0f;
	fu.fadingDest.X = fu.fadingSize.getWidth() / fu.fadingFrame;
	fu.fadingDest.Y = (fu.fadingSize.getHeight() - 4) / fu.fadingFrame;
	fu.fadingUL = fu.fadingSize.UpperLeftCorner;
	fu.fadingLR = fu.fadingSize.LowerRightCorner;
	fu.guiFading = win;
	fu.isFadein = false;
	fu.autoFadeoutFrame = 0;
	fu.signalAction = set_action;
	if(win == wPosSelect) {
		btnPSAU->setDrawImage(false);
		btnPSAD->setDrawImage(false);
		btnPSDU->setDrawImage(false);
		btnPSDD->setDrawImage(false);
	}
	if(win == wCardSelect) {
		for(int i = 0; i < 5; ++i)
			btnCardSelect[i]->setDrawImage(false);
		dField.conti_selecting = false;
	}
	if(win == wCardDisplay) {
		for(int i = 0; i < 5; ++i)
			btnCardDisplay[i]->setDrawImage(false);
	}
	fadingList.push_back(fu);
}
void Game::PopupElement(irr::gui::IGUIElement * element, int hideframe) {
	element->getParent()->bringToFront(element);
	if(!is_building)
		dField.panel = element;
	const auto prevfocused = env->getFocus();
	env->setFocus(element);
	if(prevfocused && (prevfocused->getType() == irr::gui::EGUIET_EDIT_BOX))
		env->setFocus(prevfocused);
	if(!hideframe)
		ShowElement(element);
	else ShowElement(element, hideframe);
}
void Game::WaitFrameSignal(int frame, std::unique_lock<epro::mutex>& _lck) {
	signalFrame = (gGameConfig->quick_animation && frame >= 12) ? 12 * 1000 / 60 : frame * 1000 / 60;
	frameSignal.Wait(_lck);
}
void Game::DrawThumb(const CardDataC* cp, irr::core::vector2di pos, LFList* lflist, bool drag, const irr::core::recti* cliprect, bool load_image) {
	auto code = cp->code;
	auto flit = lflist->GetLimitationIterator(cp);
	int count = 3;
	if(flit == lflist->content.end()) {
		if(lflist->whitelist)
			count = -1;
	} else
		count = flit->second;
	irr::video::ITexture* img = load_image ? imageManager.GetTextureCard(code, imgType::THUMB) : imageManager.tUnknown;
	if (!img)
		return;
	irr::core::dimension2du size = img->getOriginalSize();
	irr::core::recti dragloc = Resize(pos.X, pos.Y, pos.X + CARD_THUMB_WIDTH, pos.Y + CARD_THUMB_HEIGHT);
	irr::core::recti limitloc = Resize(pos.X, pos.Y, pos.X + 20, pos.Y + 20);
	irr::core::recti otloc = Resize(pos.X + 7, pos.Y + 50, pos.X + 37, pos.Y + 65);
	if(drag) {
		dragloc = irr::core::recti(pos.X, pos.Y, pos.X + Scale(CARD_THUMB_WIDTH * window_scale.X), pos.Y + Scale(CARD_THUMB_HEIGHT * window_scale.Y));
		limitloc = irr::core::recti(pos.X, pos.Y, pos.X + Scale(20 * window_scale.X), pos.Y + Scale(20 * window_scale.Y));
		otloc = irr::core::recti(pos.X + 7, pos.Y + 50 * window_scale.Y, pos.X + 37 * window_scale.X, pos.Y + 65 * window_scale.Y);
	}
	driver->draw2DImage(img, dragloc, irr::core::recti(0, 0, size.Width, size.Height), cliprect);
	if(!is_siding) {
		switch(count) {
			case -1:
			case 0:
				imageManager.draw2DImageFilterScaled(imageManager.tLim, limitloc, irr::core::recti(0, 0, 64, 64), cliprect, 0, true);
				break;
			case 1:
				imageManager.draw2DImageFilterScaled(imageManager.tLim, limitloc, irr::core::recti(64, 0, 128, 64), cliprect, 0, true);
				break;
			case 2:
				imageManager.draw2DImageFilterScaled(imageManager.tLim, limitloc, irr::core::recti(0, 64, 64, 128), cliprect, 0, true);
				break;
			default:
				if(cp->ot & SCOPE_LEGEND) {
					imageManager.draw2DImageFilterScaled(imageManager.tLim, limitloc, irr::core::recti(64, 64, 128, 128), cliprect, 0, true);
				}
				break;
		}
#define IDX(scope,idx) case SCOPE_##scope:\
							index = idx;\
							goto draw;
		if(gGameConfig->showScopeLabel && !lflist->whitelist) {
			// Label display logic:
			// If it contains exactly one bit between Anime, Illegal, Video Game, Custom, and Prerelease, display that.
			// Else, if it contains exactly one bit between OCG and TCG, display that.
			switch(cp->ot & ~(SCOPE_PRERELEASE | SCOPE_LEGEND)) {
				int index;
				IDX(OCG,0)
				IDX(TCG,1)
				IDX(ILLEGAL,2)
				IDX(ANIME,3)
				IDX(VIDEO_GAME,5)
				IDX(CUSTOM,6)
				IDX(SPEED,8)
				IDX(RUSH,9)
				default: break;
				draw:
				imageManager.draw2DImageFilterScaled(imageManager.tOT, otloc, irr::core::recti(0, index * 64, 128, index * 64 + 64), cliprect, 0, true);
			}
		}
#undef IDX
	}
}
#define SKCOLOR(what) skin::DECK_WINDOW_##what##_VAL
#define DECKCOLOR(what) SKCOLOR(what##_TOP_LEFT), SKCOLOR(what##_TOP_RIGHT), SKCOLOR(what##_BOTTOM_LEFT), SKCOLOR(what##_BOTTOM_RIGHT)
#define DRAWRECT(what,...) do { driver->draw2DRectangle(Resize(__VA_ARGS__), DECKCOLOR(what)); } while(0)
#define DRAWOUTLINE(what,...) do { driver->draw2DRectangleOutline(Resize(__VA_ARGS__), SKCOLOR(what##_OUTLINE)); } while(0)
void Game::DrawDeckBd() {
	const auto GetDeckSizeStr = [&](const Deck::Vector& deck, const Deck::Vector& pre_deck)->std::wstring {
		if(is_siding)
			return epro::format(L"{} ({})", deck.size(), pre_deck.size());
		return epro::to_wstring(deck.size());
	};
	const auto& current_deck = deckBuilder.GetCurrentDeck();

	//main deck
	{
		DRAWRECT(MAIN_INFO, 310, 137, 797, 157);
		DRAWOUTLINE(MAIN_INFO, 309, 136, 797, 157);

		DrawShadowText(textFont, gDataManager->GetSysString(1330), Resize(314, 136, 409, 156), Resize(1, 1, 1, 1), 0xffffffff, 0xff000000, false, true);

		const auto main_deck_size_str = GetDeckSizeStr(current_deck.main, gdeckManager->pre_deck.main);
		DrawShadowText(numFont, main_deck_size_str, Resize(379, 137, 439, 157), Resize(1, 1, 1, 1), 0xffffffff, 0xff000000, false, true);

		const auto main_types_count_str = epro::format(L"{} {} {} {} {} {}",
													  gDataManager->GetSysString(1312), deckBuilder.main_monster_count,
													  gDataManager->GetSysString(1313), deckBuilder.main_spell_count,
													  gDataManager->GetSysString(1314), deckBuilder.main_trap_count);

		const auto mainpos = Resize(310, 137, 797, 157);
		const auto mainDeckTypeSize = textFont->getDimensionustring(main_types_count_str);
		const auto pos = irr::core::recti(mainpos.LowerRightCorner.X - mainDeckTypeSize.Width - 5, mainpos.UpperLeftCorner.Y,
										  mainpos.LowerRightCorner.X, mainpos.LowerRightCorner.Y);

		DrawShadowText(textFont, main_types_count_str, pos, irr::core::recti{ 1, 1, 1, 1 }, 0xffffffff, 0xff000000, false, true);

		DRAWRECT(MAIN, 310, 160, 797, 436);
		DRAWOUTLINE(MAIN, 309, 159, 797, 436);

		const int cards_per_row = (current_deck.main.size() > 40) ? static_cast<int>((current_deck.main.size() - 41) / 4 + 11) : 10;
		const float dx = 436.0f / (cards_per_row - 1);

		for(int i = 0; i < static_cast<int>(current_deck.main.size()); ++i) {
			DrawThumb(current_deck.main[i], irr::core::vector2di(314 + (i % cards_per_row) * dx, 164 + (i / cards_per_row) * 68), deckBuilder.filterList);
			if(deckBuilder.hovered_pos == 1 && deckBuilder.hovered_seq == i)
				driver->draw2DRectangleOutline(Resize(313 + (i % cards_per_row) * dx, 163 + (i / cards_per_row) * 68, 359 + (i % cards_per_row) * dx, 228 + (i / cards_per_row) * 68), skin::DECK_WINDOW_HOVERED_CARD_OUTLINE_VAL);
		}
	}
	//extra deck
	{
		DRAWRECT(EXTRA_INFO, 310, 440, 797, 460);
		DRAWOUTLINE(EXTRA_INFO, 309, 439, 797, 460);

		DrawShadowText(textFont, gDataManager->GetSysString(1331), Resize(314, 439, 409, 459), Resize(1, 1, 1, 1), 0xffffffff, 0xff000000, false, true);

		const auto extra_deck_size_str = GetDeckSizeStr(current_deck.extra, gdeckManager->pre_deck.extra);
		DrawShadowText(numFont, extra_deck_size_str, Resize(379, 440, 439, 460), Resize(1, 1, 1, 1), 0xffffffff, 0xff000000, false, true);

		const auto extra_types_count_str = epro::format(L"{} {} {} {} {} {} {} {} {} {}",
													   gDataManager->GetSysString(1056), deckBuilder.extra_fusion_count,
													   gDataManager->GetSysString(1073), deckBuilder.extra_xyz_count,
													   gDataManager->GetSysString(1063), deckBuilder.extra_synchro_count,
													   gDataManager->GetSysString(1076), deckBuilder.extra_link_count,
													   gDataManager->GetSysString(1057), deckBuilder.extra_rush_ritual_count);

		const auto extrapos = Resize(310, 440, 797, 460);
		const auto extraDeckTypeSize = textFont->getDimensionustring(extra_types_count_str);
		const auto pos = irr::core::recti(extrapos.LowerRightCorner.X - extraDeckTypeSize.Width - 5, extrapos.UpperLeftCorner.Y,
										  extrapos.LowerRightCorner.X, extrapos.LowerRightCorner.Y);

		DrawShadowText(textFont, extra_types_count_str, pos, irr::core::recti{ 1, 1, 1, 1 }, 0xffffffff, 0xff000000, false, true);

		DRAWRECT(EXTRA, 310, 463, 797, 533);
		DRAWOUTLINE(EXTRA, 309, 462, 797, 533);

		const float dx = (current_deck.extra.size() <= 10) ? (436.0f / 9.0f) : (436.0f / (current_deck.extra.size() - 1));

		for(size_t i = 0; i < current_deck.extra.size(); ++i) {
			DrawThumb(current_deck.extra[i], irr::core::vector2di(314 + i * dx, 466), deckBuilder.filterList);
			if(deckBuilder.hovered_pos == 2 && deckBuilder.hovered_seq == (int)i)
				driver->draw2DRectangleOutline(Resize(313 + i * dx, 465, 359 + i * dx, 531), skin::DECK_WINDOW_HOVERED_CARD_OUTLINE_VAL);
		}
	}
	//side deck
	{
		DRAWRECT(SIDE_INFO, 310, 537, 797, 557);
		DRAWOUTLINE(SIDE_INFO, 309, 536, 797, 557);

		DrawShadowText(textFont, gDataManager->GetSysString(1332), Resize(314, 536, 409, 556), Resize(1, 1, 1, 1), 0xffffffff, 0xff000000, false, true);

		const auto side_deck_size_str = GetDeckSizeStr(current_deck.side, gdeckManager->pre_deck.side);
		DrawShadowText(numFont, side_deck_size_str, Resize(379, 536, 439, 556), Resize(1, 1, 1, 1), 0xffffffff, 0xff000000, false, true);

		const auto side_types_count_str = epro::format(L"{} {} {} {} {} {}",
													  gDataManager->GetSysString(1312), deckBuilder.side_monster_count,
													  gDataManager->GetSysString(1313), deckBuilder.side_spell_count,
													  gDataManager->GetSysString(1314), deckBuilder.side_trap_count);

		const auto sidepos = Resize(310, 537, 797, 557);
		const auto sideDeckTypeSize = textFont->getDimensionustring(side_types_count_str);
		const auto pos = irr::core::recti(sidepos.LowerRightCorner.X - sideDeckTypeSize.Width - 5, sidepos.UpperLeftCorner.Y,
										  sidepos.LowerRightCorner.X, sidepos.LowerRightCorner.Y);

		DrawShadowText(textFont, side_types_count_str, pos, irr::core::recti{ 1, 1, 1, 1 }, 0xffffffff, 0xff000000, false, true);
		DRAWRECT(SIDE, 310, 560, 797, 630);
		DRAWOUTLINE(SIDE, 309, 559, 797, 630);

		const float dx = (current_deck.side.size() <= 10) ? (436.0f / 9.0f) : (436.0f / (current_deck.side.size() - 1));

		for(size_t i = 0; i < current_deck.side.size(); ++i) {
			DrawThumb(current_deck.side[i], irr::core::vector2di(314 + i * dx, 564), deckBuilder.filterList);
			if(deckBuilder.hovered_pos == 3 && deckBuilder.hovered_seq == (int)i)
				driver->draw2DRectangleOutline(Resize(313 + i * dx, 563, 359 + i * dx, 629), skin::DECK_WINDOW_HOVERED_CARD_OUTLINE_VAL);
		}
	}
	//search result
	{
		DRAWRECT(SEARCH_RESULT_INFO, 805, 137, 915, 157);
		DRAWOUTLINE(SEARCH_RESULT_INFO, 804, 136, 915, 157);

		DrawShadowText(textFont, gDataManager->GetSysString(1333), Resize(809, 136, 914, 156), Resize(1, 1, 1, 1), 0xffffffff, 0xff000000, false, true);

		const auto tmpstring = gDataManager->GetSysString(1333);
		const auto size = textFont->getDimensionustring(tmpstring).Width + ResizeX(5);
		const auto pos = irr::core::recti(ResizeX(809) + size, ResizeY(136), ResizeX(809) + size + 10, ResizeY(156));
		DrawShadowText(numFont, deckBuilder.result_string, pos, Resize(0, 1, 0, 1), 0xffffffff, 0xff000000, false, true);

		DRAWRECT(SEARCH_RESULT, 805, 160, 1020, 630);
		DRAWOUTLINE(SEARCH_RESULT, 804, 159, 1020, 630);

		const int prev_pos = deckBuilder.scroll_pos;
		deckBuilder.scroll_pos = floor(scrFilter->getPos() / DECK_SEARCH_SCROLL_STEP);

		const bool draw_thumb = std::abs(prev_pos - deckBuilder.scroll_pos) < (10.0f * 60.0f / 1000.0f) * delta_time;
		const int card_position = deckBuilder.scroll_pos;
		const int height_offset = (scrFilter->getPos() % DECK_SEARCH_SCROLL_STEP) * -1.f * 0.65f;
		const irr::core::recti rect = Resize(805, 160, 1020, 630);

		//loads the thumb of one card before and one after to make the scroll smoother
		int i = (card_position > 0) ? -1 : 0;
		for(; i < 9 && (i + card_position) < (int)deckBuilder.results.size(); ++i) {
			auto ptr = deckBuilder.results[i + card_position];
			if(deckBuilder.hovered_pos == 4 && deckBuilder.hovered_seq == i)
				driver->draw2DRectangle(skin::DECK_WINDOW_HOVERED_CARD_RESULT_VAL, Resize(806, height_offset + 164 + i * 66, 1019, height_offset + 230 + i * 66), &rect);
			DrawThumb(ptr, irr::core::vector2di(810, height_offset + 165 + i * 66), deckBuilder.filterList, false, &rect, draw_thumb);
			if(ptr->type & TYPE_MONSTER) {
				DrawShadowTextPos(textFont, gDataManager->GetName(ptr->code), Resize(859, height_offset + 164 + i * 66, 955, height_offset + 185 + i * 66),
								  Resize(860, height_offset + 165 + i * 66, 955, height_offset + 185 + i * 66), 0xffffffff, 0xff000000, false, false, &rect);
				if(ptr->type & TYPE_LINK) {
					DrawShadowTextPos(textFont, epro::format(L"{}/{}", gDataManager->FormatAttribute(ptr->attribute), gDataManager->FormatRace(ptr->race)),
									  Resize(859, height_offset + 186 + i * 66, 955, height_offset + 207 + i * 66),
									  Resize(860, height_offset + 187 + i * 66, 955, height_offset + 207 + i * 66), 0xffffffff, 0xff000000, false, false, &rect);
				} else {
					const wchar_t* form = L"\u2605";
					if(ptr->type & TYPE_XYZ) form = L"\u2606";
					DrawShadowTextPos(textFont, epro::format(L"{}/{} {}{}", gDataManager->FormatAttribute(ptr->attribute), gDataManager->FormatRace(ptr->race), form, ptr->level),
									  Resize(859, height_offset + 186 + i * 66, 955, height_offset + 207 + i * 66),
									  Resize(860, height_offset + 187 + i * 66, 955, height_offset + 207 + i * 66), 0xffffffff, 0xff000000, false, false, &rect);
				}
			} else {
				DrawShadowTextPos(textFont, gDataManager->GetName(ptr->code), Resize(859, height_offset + 164 + i * 66, 955, height_offset + 185 + i * 66),
								  Resize(860, height_offset + 165 + i * 66, 955, height_offset + 185 + i * 66), 0xffffffff, 0xff000000, false, false, &rect);
				DrawShadowTextPos(textFont, gDataManager->FormatType(ptr->type), Resize(859, height_offset + 186 + i * 66, 955, height_offset + 207 + i * 66),
								  Resize(860, height_offset + 187 + i * 66, 955, height_offset + 207 + i * 66), 0xffffffff, 0xff000000, false, false, &rect);
			}
			auto GetScopeString = [&ptr]()->std::wstring {
				auto scope = gDataManager->FormatScope(ptr->ot, true);
				if(ptr->type & TYPE_MONSTER) {
					std::wstring buffer;
					if(ptr->type & TYPE_LINK) {
						if(ptr->attack < 0)
							buffer = epro::format(L"?/Link {}\t", ptr->level);
						else
							buffer = epro::format(L"{}/Link {}\t", ptr->attack, ptr->level);
					} else {
						if(ptr->attack < 0 && ptr->defense < 0)
							buffer = L"?/?";
						else if(ptr->attack < 0)
							buffer = epro::format(L"?/{}", ptr->defense);
						else if(ptr->defense < 0)
							buffer = epro::format(L"{}/?", ptr->attack);
						else
							buffer = epro::format(L"{}/{}", ptr->attack, ptr->defense);
					}
					if(ptr->type & TYPE_PENDULUM)
						buffer.append(epro::format(L" {}/{}", ptr->lscale, ptr->rscale));
					if(!scope.empty())
						return epro::format(L"{} [{}]", buffer, scope);
					return buffer;
				}
				if(!scope.empty())
					return epro::format(L"[{}]", scope);
				return L"";
			};
			DrawShadowTextPos(textFont, GetScopeString(), Resize(859, height_offset + 208 + i * 66, 955, height_offset + 229 + i * 66),
							  Resize(860, height_offset + 209 + i * 66, 955, height_offset + 229 + i * 66), 0xffffffff, 0xff000000, false, false, &rect);
		}
	}
	if(deckBuilder.is_draging)
		DrawThumb(deckBuilder.dragging_pointer, irr::core::vector2di(deckBuilder.dragx - Scale(CARD_THUMB_WIDTH / 2), deckBuilder.dragy - Scale(CARD_THUMB_HEIGHT / 2)), deckBuilder.filterList, true);
}
#undef DRAWRECT
#undef DECKCOLOR
#undef SKCOLOR
}
