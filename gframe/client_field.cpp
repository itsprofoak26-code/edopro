#include <algorithm>
#include "utils.h"
#include "game_config.h"
#include <IGUIWindow.h>
#include <IGUIStaticText.h>
#include <IGUIScrollBar.h>
#include <IGUIListBox.h>
#include <IGUIEditBox.h>
#include <IGUICheckBox.h>
#include <IVideoDriver.h>
#include <ICameraSceneNode.h>
#include "game.h"
#include "client_field.h"
#include "client_card.h"
#include "duelclient.h"
#include "data_manager.h"
#include "image_manager.h"
#include "game.h"
#include "materials.h"
#include "core_utils.h"
#include "CGUIImageButton/CGUIImageButton.h"
#include "CGUITTFont/CGUITTFont.h"
#include "custom_skin_enum.h"
#include "fmt.h"

namespace ygo {

ClientField::ClientField() {
	panel = nullptr;
	hovered_card = nullptr;
	clicked_card = nullptr;
	highlighting_card = nullptr;
	hovered_controler = 0;
	hovered_location = 0;
	hovered_sequence = 0;
	selectable_field = 0;
	selected_field = 0;
	for(auto& act : deck_act) act = false;
	for(auto& act : grave_act) act = false;
	for(auto& act : remove_act) act = false;
	for(auto& act : extra_act) act = false;
	for(auto& act : pzone_act) act = false;
	conti_act = false;
	deck_reversed = false;
	conti_selecting = false;
	for(int p = 0; p < MAX_SIDES; ++p) {
		skills[p] = nullptr;
		mzone[p].resize(7, nullptr);
		szone[p].resize(8, nullptr);
	}
}

void ClientField::CloseCardDisplay() {
	display_cards.clear();
	if(mainGame->wCardDisplay->isVisible()) {
		mainGame->HideElement(mainGame->wCardDisplay);
		mainGame->stCardListTip->setVisible(false);
	}
}
void ClientField::CloseCardDisplayWith(const ClientCard* pcard) {
	if(std::find(display_cards.begin(), display_cards.end(), pcard) != display_cards.end())
		CloseCardDisplay();
}
void ClientField::DeleteLimboCards() {
	for(auto* pcard : limbo_temp) {
		selectable_cards.erase(std::remove(selectable_cards.begin(), selectable_cards.end(), pcard), selectable_cards.end());
		delete pcard;
	}
	limbo_temp.clear();
}
void ClientField::Clear() {
	// Every list a window may still show, while it is open or fading out
	CloseCardDisplay();
	selectable_cards.clear();
	selected_cards.clear();
	must_select_cards.clear();
	selectsum_cards.clear();
	selectsum_all.clear();
	conti_cards.clear();
	auto ClearVector = [](auto& vec) {
		for(auto& pcard : vec)
			delete pcard;
		vec = {};
	};
	for(int i = 0; i < MAX_SIDES; ++i) {
		ClearVector(mzone[i]);
		ClearVector(szone[i]);
		mzone[i].resize(7, nullptr);
		szone[i].resize(8, nullptr);
		ClearVector(deck[i]);
		ClearVector(hand[i]);
		ClearVector(grave[i]);
		ClearVector(remove[i]);
		ClearVector(extra[i]);
	}
	ClearVector(limbo_temp);
	ClearVector(overlay_cards);
	overlay_cards.clear();
	for(int i = 0; i < MAX_SIDES; ++i) {
		delete skills[i];
		skills[i] = nullptr;
		extra_p_count[i] = 0;
		player_desc_hints[i].clear();
	}
	for(auto& conditions : side_conditions)
		conditions.clear();
	for(auto& team : team_locks)
		for(auto& locks : team)
			locks.clear();
	chains.clear();
	current_chain.chain_card = nullptr;
	current_chain.target.clear();
	activatable_cards.clear();
	queued_panel_confirm_cards.clear();
	summonable_cards.clear();
	spsummonable_cards.clear();
	msetable_cards.clear();
	ssetable_cards.clear();
	reposable_cards.clear();
	attackable_cards.clear();
	sort_list.clear();
	disabled_field = 0;
	panel = 0;
	hovered_card = 0;
	clicked_card = 0;
	command_card = nullptr;
	attacker = nullptr;
	attack_target = nullptr;
	highlighting_card = 0;
	hovered_controler = 0;
	hovered_location = 0;
	hovered_sequence = 0;
	selectable_field = 0;
	selected_field = 0;
	for(auto& act : deck_act) act = false;
	for(auto& act : grave_act) act = false;
	for(auto& act : remove_act) act = false;
	for(auto& act : extra_act) act = false;
	for(auto& act : pzone_act) act = false;
	conti_act = false;
	conti_selecting = false;
	deck_reversed = false;
}
void ClientField::Initial(uint8_t player, uint32_t deckc, uint32_t extrac) {
	ClientCard* pcard;
	for(uint32_t i = 0; i < deckc; ++i) {
		pcard = new ClientCard{};
		deck[player].push_back(pcard);
		pcard->owner = player;
		pcard->controler = player;
		pcard->location = LOCATION_DECK;
		pcard->sequence = i;
		pcard->position = POS_FACEDOWN_DEFENSE;
		pcard->UpdateDrawCoordinates(true);
	}
	for(uint32_t i = 0; i < extrac; ++i) {
		pcard = new ClientCard{};
		extra[player].push_back(pcard);
		pcard->owner = player;
		pcard->controler = player;
		pcard->location = LOCATION_EXTRA;
		pcard->sequence = i;
		pcard->position = POS_FACEDOWN_DEFENSE;
		pcard->UpdateDrawCoordinates(true);
	}
}
uint64_t ClientField::ZoneFlag(uint8_t side, uint8_t location, uint32_t sequence) {
	return uint64_t{ 1 } << (sequence + 16 * side + (location == LOCATION_MZONE ? 0 : 8));
}
uint64_t ClientField::SharedZoneFlag(uint8_t side, uint32_t sequence) {
	const int sides = mainGame->Sides();
	return ZoneFlag(static_cast<uint8_t>((side + (sequence == 5 ? 1 : sides - 1)) % sides), LOCATION_MZONE, 11 - sequence);
}
std::vector<uint8_t> ClientField::ZoneAnswer(uint64_t zones) {
	std::vector<uint8_t> answer;
	for(uint32_t bit = 0; bit < 64; ++bit) {
		if(!(zones & (uint64_t{ 1 } << bit)))
			continue;
		const bool monster = bit % 16 < 8;
		answer.push_back(mainGame->WireTeam(static_cast<uint8_t>(bit / 16)));
		answer.push_back(monster ? LOCATION_MZONE : LOCATION_SZONE);
		answer.push_back(static_cast<uint8_t>(monster ? bit % 16 : bit % 16 - 8));
	}
	return answer;
}
void ClientField::ForgetCard(ClientCard* pcard) {
	for(auto* pointer : { &hovered_card, &clicked_card, &command_card, &highlighting_card, &attacker, &attack_target }) {
		if(*pointer == pcard)
			*pointer = nullptr;
	}
	CloseCardDisplayWith(pcard);
	pcard->ClearTarget();
	if(pcard->equipTarget)
		pcard->equipTarget->equipped.erase(pcard);
	for(auto* equip : pcard->equipped)
		equip->equipTarget = nullptr;
	for(auto* chain : { &current_chain }) {
		chain->target.erase(pcard);
		if(chain->chain_card == pcard)
			chain->chain_card = nullptr;
	}
	for(auto& chain : chains) {
		chain.target.erase(pcard);
		if(chain.chain_card == pcard)
			chain.chain_card = nullptr;
	}
}
void ClientField::RemoveTeam(uint8_t side) {
	auto forget = [this](ClientCard* pcard) {
		ForgetCard(pcard);
		delete pcard;
	};
	// Its Graveyard and banished cards stay: the other teams can still use them
	for(auto* pile : { &deck[side], &hand[side], &extra[side] }) {
		for(auto* pcard : *pile)
			forget(pcard);
		pile->clear();
	}
	if(skills[side])
		forget(std::exchange(skills[side], nullptr));
	extra_p_count[side] = 0;
	player_desc_hints[side].clear();
	side_conditions[side].clear();
	for(auto& locks : team_locks[side])
		locks.clear();
}
std::vector<ClientCard*>* ClientField::GetList(uint8_t location, uint8_t controler) {
	if(controler >= MAX_SIDES)
		return nullptr;
	switch(location) {
	case LOCATION_DECK:
		return &deck[controler];
		break;
	case LOCATION_HAND:
		return &hand[controler];
		break;
	case LOCATION_MZONE:
		return &mzone[controler];
		break;
	case LOCATION_SZONE:
		return &szone[controler];
		break;
	case LOCATION_GRAVE:
		return &grave[controler];
		break;
	case LOCATION_REMOVED:
		return &remove[controler];
		break;
	case LOCATION_EXTRA:
		return &extra[controler];
		break;
	}
	return nullptr;
}
ClientCard* ClientField::GetCard(uint8_t controler, uint8_t location, size_t sequence, size_t sub_seq) {
	bool is_xyz = (location & LOCATION_OVERLAY) != 0;
	auto lst = GetList(location & (~LOCATION_OVERLAY), controler);
	if(!lst)
		return 0;
	if(is_xyz) {
		if(sequence >= lst->size())
			return 0;
		ClientCard* scard = (*lst)[sequence];
		if(scard && scard->overlayed.size() > sub_seq)
			return scard->overlayed[sub_seq];
		else
			return 0;
	} else {
		if(sequence >= lst->size())
			return 0;
		return (*lst)[sequence];
	}
}
void ClientField::AddCard(ClientCard* pcard, uint8_t controler, uint8_t location, uint32_t sequence) {
	pcard->controler = controler;
	pcard->location = location;
	pcard->sequence = sequence;
	float z_increase = mainGame->IsTopdown() ? 0.0f : 0.01f;
	switch(location) {
	case LOCATION_DECK: {
		if (sequence != 0 || deck[controler].empty()) {
			deck[controler].push_back(pcard);
			pcard->sequence = static_cast<uint32_t>(deck[controler].size() - 1);
		} else {
			deck[controler].push_back(0);
			for(auto i = deck[controler].size() - 1; i > 0; --i) {
				deck[controler][i] = deck[controler][i - 1];
				deck[controler][i]->sequence++;
				deck[controler][i]->curPos.Z += z_increase;
				deck[controler][i]->mTransform.setTranslation(deck[controler][i]->curPos);
			}
			deck[controler][0] = pcard;
			pcard->sequence = 0;
		}
		pcard->is_reversed = false;
		break;
	}
	case LOCATION_HAND: {
		hand[controler].push_back(pcard);
		pcard->sequence = static_cast<uint32_t>(hand[controler].size() - 1);
		break;
	}
	case LOCATION_MZONE: {
		mzone[controler][sequence] = pcard;
		break;
	}
	case LOCATION_SZONE: {
		szone[controler][sequence] = pcard;
		break;
	}
	case LOCATION_GRAVE: {
		grave[controler].push_back(pcard);
		pcard->sequence = static_cast<uint32_t>(grave[controler].size() - 1);
		break;
	}
	case LOCATION_REMOVED: {
		remove[controler].push_back(pcard);
		pcard->sequence = static_cast<uint32_t>(remove[controler].size() - 1);
		break;
	}
	case LOCATION_EXTRA: {
		if(extra_p_count[controler] == 0 || (pcard->position & POS_FACEUP)) {
			extra[controler].push_back(pcard);
			pcard->sequence = static_cast<uint32_t>(extra[controler].size() - 1);
		} else {
			extra[controler].push_back(0);
			auto p = extra[controler].size() - extra_p_count[controler] - 1;
			for(auto i = extra[controler].size() - 1; i > p; --i) {
				extra[controler][i] = extra[controler][i - 1];
				extra[controler][i]->sequence++;
				extra[controler][i]->curPos.Z += z_increase;
				extra[controler][i]->mTransform.setTranslation(extra[controler][i]->curPos);
			}
			extra[controler][p] = pcard;
			pcard->sequence = static_cast<uint32_t>(p);
		}
		if (pcard->position & POS_FACEUP)
			extra_p_count[controler]++;
		break;
	}
	}
}
ClientCard* ClientField::RemoveCard(uint8_t controler, uint8_t location, uint32_t sequence) {
	auto RemoveFromPile = [&](auto& pile) {
		float z_decrease = mainGame->IsTopdown() ? 0.0f : 0.01f;
		auto pcard = pile[controler][sequence];
		for(size_t i = sequence; i < pile[controler].size() - 1; ++i) {
			pile[controler][i] = pile[controler][i + 1];
			pile[controler][i]->sequence--;
			pile[controler][i]->curPos.Z -= z_decrease;
			pile[controler][i]->mTransform.setTranslation(pile[controler][i]->curPos);
		}
		pile[controler].pop_back();
		return pcard;
	};
	ClientCard* pcard = nullptr;
	switch (location) {
	case LOCATION_DECK: {
		pcard = RemoveFromPile(deck);
		break;
	}
	case LOCATION_HAND: {
		pcard = hand[controler][sequence];
		for (size_t i = sequence; i < hand[controler].size() - 1; ++i) {
			hand[controler][i] = hand[controler][i + 1];
			hand[controler][i]->sequence--;
		}
		hand[controler].pop_back();
		break;
	}
	case LOCATION_MZONE: {
		std::swap(pcard, mzone[controler][sequence]);
		break;
	}
	case LOCATION_SZONE: {
		std::swap(pcard, szone[controler][sequence]);
		break;
	}
	case LOCATION_GRAVE: {
		pcard = RemoveFromPile(grave);
		break;
	}
	case LOCATION_REMOVED: {
		pcard = RemoveFromPile(remove);
		break;
	}
	case LOCATION_EXTRA: {
		pcard = RemoveFromPile(extra);
		if (pcard->position & POS_FACEUP)
			extra_p_count[controler]--;
		break;
	}
	}
	pcard->location = 0;
	return pcard;
}
void ClientField::UpdateCard(uint8_t controler, uint8_t location, uint32_t sequence, const uint8_t* data, uint32_t len) {
	ClientCard* pcard = GetCard(controler, location, sequence);
	if(pcard) {
		if(mainGame->dInfo.compat_mode)
			len = BufferIO::Read<uint32_t>(data);
		pcard->UpdateInfo(CoreUtils::Query{ data, mainGame->dInfo.compat_mode, len, mainGame->dInfo.legacy_race_size });
	}
}
void ClientField::UpdateFieldCard(uint8_t controler, uint8_t location, const uint8_t* data, uint32_t len) {
	auto lst = GetList(location, controler);
	if(!lst)
		return;
	CoreUtils::QueryStream stream{ data, mainGame->dInfo.compat_mode, len, mainGame->dInfo.legacy_race_size };
	auto cit = lst->begin();
	for(const auto& query : stream.GetQueries()) {
		// The server may describe more cards than this list holds (e.g. a refresh sent while cards
		// were still arriving): stop at the end of the list instead of running past it
		if(cit == lst->end())
			break;
		auto pcard = *cit++;
		if(pcard)
			pcard->UpdateInfo(query);
	}
	// team play: duelist tags may have just arrived, so re-lay out the hand split
	if((location & (LOCATION_HAND | LOCATION_DECK | LOCATION_EXTRA)) && IsTeamPlay()) {
		for(auto& pcard : *lst)
			if(pcard && !pcard->is_moving)
				pcard->UpdateDrawCoordinates(true);
	}
}
void ClientField::ClearCommandFlag() {
	auto ClearFlag = [](const std::vector<ClientCard*>& map) { for(auto& pcard : map) pcard->cmdFlag = 0; };
	ClearFlag(activatable_cards);
	ClearFlag(summonable_cards);
	ClearFlag(spsummonable_cards);
	ClearFlag(msetable_cards);
	ClearFlag(ssetable_cards);
	ClearFlag(reposable_cards);
	ClearFlag(attackable_cards);
	conti_cards.clear();
	for(auto& act : deck_act) act = false;
	for(auto& act : grave_act) act = false;
	for(auto& act : remove_act) act = false;
	for(auto& act : extra_act) act = false;
	for(auto& act : pzone_act) act = false;
	conti_act = false;
}
void ClientField::ClearPromptMarks() {
	auto clear = [](const auto& cards) {
		for(auto* pcard : cards) {
			if(!pcard)
				continue;
			pcard->cmdFlag = 0;
			pcard->chain_code = 0;
			pcard->is_selectable = false;
			pcard->is_selected = false;
		}
	};
	for(int p = 0; p < MAX_SIDES; ++p) {
		for(const auto* zone : { &deck[p], &hand[p], &mzone[p], &szone[p], &grave[p], &remove[p], &extra[p] })
			clear(*zone);
		if(skills[p])
			skills[p]->cmdFlag = 0;
		deck_act[p] = grave_act[p] = remove_act[p] = extra_act[p] = pzone_act[p] = false;
	}
	clear(overlay_cards);
	clear(limbo_temp);
	conti_cards.clear();
	conti_act = false;
}
void ClientField::ClearSelect() {
	for(auto& pcard : selectable_cards) {
		pcard->is_selectable = false;
		pcard->is_selected = false;
	}
}
void ClientField::ClearChainSelect() {
	for(auto& pcard : activatable_cards) {
		pcard->cmdFlag = 0;
		pcard->chain_code = 0;
		pcard->is_selectable = false;
		pcard->is_selected = false;
	}
	conti_cards.clear();
	for(auto& act : deck_act) act = false;
	for(auto& act : grave_act) act = false;
	for(auto& act : remove_act) act = false;
	for(auto& act : extra_act) act = false;
	for(auto& act : pzone_act) act = false;
	conti_act = false;
}
// needs to be synchronized with EGET_SCROLL_BAR_CHANGED
void ClientField::ShowSelectCard(bool buttonok, bool chain) {
	size_t startpos;
	size_t ct;
	if(selectable_cards.size() <= 5) {
		startpos = 30 + 125 * (5 - selectable_cards.size()) / 2;
		ct = selectable_cards.size();
	} else {
		startpos = 30;
		ct = 5;
	}
	for(size_t i = 0; i < ct; ++i) {
		auto& curstring = mainGame->stCardPos[i];
		auto& curcard = selectable_cards[i];
		curstring->enableOverrideColor(false);
		// image
		if(curcard->code)
			mainGame->imageLoading[mainGame->btnCardSelect[i]] = curcard->code;
		else if(conti_selecting)
			mainGame->imageLoading[mainGame->btnCardSelect[i]] = curcard->chain_code;
		else
			mainGame->btnCardSelect[i]->setImage(mainGame->imageManager.tCover[curcard->controler ? 1 : 0]);
		mainGame->btnCardSelect[i]->setRelativePosition(mainGame->Scale<irr::s32>(static_cast<irr::s32>(startpos + i * 125), 55, static_cast<irr::s32>(startpos + 120 + i * 125), 225));
		mainGame->btnCardSelect[i]->setPressed(false);
		mainGame->btnCardSelect[i]->setVisible(true);
		if(mainGame->dInfo.curMsg != MSG_SORT_CHAIN && mainGame->dInfo.curMsg != MSG_SORT_CARD) {
			sort_list.clear();
			// text
			std::wstring text = L"";
			if(conti_selecting)
				text = std::wstring{ DataManager::unknown_string };
			else if(curcard->location == LOCATION_OVERLAY) {
				text = epro::format(L"{}[{}]({})", gDataManager->FormatLocation(curcard->overlayTarget->location, curcard->overlayTarget->sequence),
					curcard->overlayTarget->sequence + 1, curcard->sequence + 1);
			} else if(curcard->location) {
				text = epro::format(L"{}[{}]", gDataManager->FormatLocation(curcard->location, curcard->sequence),
					curcard->sequence + 1);
			}
			curstring->setText(text.data());
			// color
			if (curcard->is_selected)
				curstring->setBackgroundColor(skin::DUELFIELD_CARD_SELECTED_WINDOW_BACKGROUND_VAL);
			else {
				if(conti_selecting)
					curstring->setBackgroundColor(skin::DUELFIELD_CARD_SELF_WINDOW_BACKGROUND_VAL);
				else if(curcard->location == LOCATION_OVERLAY) {
					if(curcard->owner != curcard->overlayTarget->controler)
						curstring->setOverrideColor(skin::DUELFIELD_CARD_SELECT_WINDOW_OVERLAY_TEXT_VAL);
					if(curcard->overlayTarget->controler)
						curstring->setBackgroundColor(skin::DUELFIELD_CARD_OPPONENT_WINDOW_BACKGROUND_VAL);
					else
						curstring->setBackgroundColor(skin::DUELFIELD_CARD_SELF_WINDOW_BACKGROUND_VAL);
				} else if(curcard->location == LOCATION_DECK || curcard->location == LOCATION_EXTRA || curcard->location == LOCATION_REMOVED) {
					if(curcard->position & POS_FACEDOWN)
						curstring->setOverrideColor(skin::DUELFIELD_CARD_SELECT_WINDOW_SET_TEXT_VAL);
					if(curcard->controler)
						curstring->setBackgroundColor(skin::DUELFIELD_CARD_OPPONENT_WINDOW_BACKGROUND_VAL);
					else
						curstring->setBackgroundColor(skin::DUELFIELD_CARD_SELF_WINDOW_BACKGROUND_VAL);
				} else {
					if(curcard->controler)
						curstring->setBackgroundColor(skin::DUELFIELD_CARD_OPPONENT_WINDOW_BACKGROUND_VAL);
					else
						curstring->setBackgroundColor(skin::DUELFIELD_CARD_SELF_WINDOW_BACKGROUND_VAL);
				}
			}
		} else {
			if(sort_list[i]) {
				curstring->setText(epro::to_wstring(sort_list[i]).data());
			} else
				curstring->setText(L"");
			curstring->setBackgroundColor(skin::DUELFIELD_CARD_SELF_WINDOW_BACKGROUND_VAL);
		}
		curstring->setVisible(true);
		curstring->setRelativePosition(mainGame->Scale<irr::s32>(static_cast<irr::s32>(startpos + i * 125), 30, static_cast<irr::s32>(startpos + 120 + i * 125), 50));
	}
	if(selectable_cards.size() <= 5) {
		for(auto i = selectable_cards.size(); i < 5; ++i) {
			mainGame->btnCardSelect[i]->setVisible(false);
			mainGame->stCardPos[i]->setVisible(false);
		}
		mainGame->scrCardList->setPos(0);
		mainGame->scrCardList->setVisible(false);
	} else {
		mainGame->scrCardList->setVisible(true);
		mainGame->scrCardList->setMin(0);
		mainGame->scrCardList->setMax(static_cast<irr::s32>(selectable_cards.size() - 5) * 10 + 9);
		mainGame->scrCardList->setPos(0);
	}
	mainGame->btnSelectOK->setVisible(buttonok);
	mainGame->PopupElement(mainGame->wCardSelect);
}
void ClientField::ShowChainCard() {
	sort_list.clear();
	size_t startpos;
	size_t ct;
	if(selectable_cards.size() <= 5) {
		startpos = 30 + 125 * (5 - selectable_cards.size()) / 2;
		ct = selectable_cards.size();
	} else {
		startpos = 30;
		ct = 5;
	}
	for(size_t i = 0; i < ct; ++i) {
		auto& curstring = mainGame->stCardPos[i];
		auto& curcard = selectable_cards[i];
		if(curcard->code)
			mainGame->imageLoading[mainGame->btnCardSelect[i]] = curcard->code;
		else
			mainGame->btnCardSelect[i]->setImage(mainGame->imageManager.tCover[curcard->controler ? 1 : 0]);
		mainGame->btnCardSelect[i]->setRelativePosition(mainGame->Scale<irr::s32>(static_cast<irr::s32>(startpos + i * 125), 55, static_cast<irr::s32>(startpos + 120 + i * 125), 225));
		mainGame->btnCardSelect[i]->setPressed(false);
		mainGame->btnCardSelect[i]->setVisible(true);
		curstring->setText(epro::format(L"{}[{}]", gDataManager->FormatLocation(curcard->location, curcard->sequence),
			curcard->sequence + 1).data());
		if(curcard->location == LOCATION_OVERLAY) {
			if(curcard->owner != curcard->overlayTarget->controler)
				curstring->setOverrideColor(skin::DUELFIELD_CARD_SELECT_WINDOW_OVERLAY_TEXT_VAL);
			if(curcard->overlayTarget->controler)
				curstring->setBackgroundColor(skin::DUELFIELD_CARD_OPPONENT_WINDOW_BACKGROUND_VAL);
			else
				curstring->setBackgroundColor(skin::DUELFIELD_CARD_SELF_WINDOW_BACKGROUND_VAL);
		} else {
			if(curcard->controler)
				curstring->setBackgroundColor(skin::DUELFIELD_CARD_OPPONENT_WINDOW_BACKGROUND_VAL);
			else
				curstring->setBackgroundColor(skin::DUELFIELD_CARD_SELF_WINDOW_BACKGROUND_VAL);
		}
		curstring->setVisible(true);
		curstring->setRelativePosition(mainGame->Scale<irr::s32>(static_cast<irr::s32>(startpos + i * 125), 30, static_cast<irr::s32>(startpos + 120 + i * 125), 50));
	}
	if(selectable_cards.size() <= 5) {
		for(auto i = selectable_cards.size(); i < 5; ++i) {
			mainGame->btnCardSelect[i]->setVisible(false);
			mainGame->stCardPos[i]->setVisible(false);
		}
		mainGame->scrCardList->setPos(0);
		mainGame->scrCardList->setVisible(false);
	} else {
		mainGame->scrCardList->setVisible(true);
		mainGame->scrCardList->setMin(0);
		mainGame->scrCardList->setMax(static_cast<irr::s32>(selectable_cards.size() - 5) * 10 + 9);
		mainGame->scrCardList->setPos(0);
	}
	if(!chain_forced)
		mainGame->btnSelectOK->setVisible(true);
	else mainGame->btnSelectOK->setVisible(false);
	mainGame->PopupElement(mainGame->wCardSelect);
}
void ClientField::ShowLocationCard() {
	size_t startpos;
	size_t ct;
	if(display_cards.size() <= 5) {
		startpos = 30 + 125 * (5 - display_cards.size()) / 2;
		ct = display_cards.size();
	} else {
		startpos = 30;
		ct = 5;
	}
	for(size_t i = 0; i < ct; ++i) {
		auto& curstring = mainGame->stDisplayPos[i];
		auto& curcard = display_cards[i];
		curstring->enableOverrideColor(false);
		if(curcard->code)
			mainGame->imageLoading[mainGame->btnCardDisplay[i]] = curcard->code;
		else
			mainGame->btnCardDisplay[i]->setImage(mainGame->imageManager.tCover[curcard->controler ? 1 : 0]);
		mainGame->btnCardDisplay[i]->setRelativePosition(mainGame->Scale<irr::s32>(static_cast<irr::s32>(startpos + i * 125), 55, static_cast<irr::s32>(startpos + 120 + i * 125), 225));
		mainGame->btnCardDisplay[i]->setPressed(false);
		mainGame->btnCardDisplay[i]->setVisible(true);
		std::wstring text;
		if(curcard->location == LOCATION_OVERLAY) {
			text = epro::format(L"{}[{}]({})", gDataManager->FormatLocation(curcard->overlayTarget->location, curcard->overlayTarget->sequence),
				curcard->overlayTarget->sequence + 1, curcard->sequence + 1);
		} else if(curcard->location) {
			text = epro::format(L"{}[{}]", gDataManager->FormatLocation(curcard->location, curcard->sequence),
				curcard->sequence + 1);
		}
		curstring->setText(text.data());
		if(curcard->location == LOCATION_OVERLAY) {
			if(curcard->owner != curcard->overlayTarget->controler)
				curstring->setOverrideColor(skin::DUELFIELD_CARD_SELECT_WINDOW_OVERLAY_TEXT_VAL);
			if(curcard->overlayTarget->controler)
				curstring->setBackgroundColor(skin::DUELFIELD_CARD_OPPONENT_WINDOW_BACKGROUND_VAL);
			else
				curstring->setBackgroundColor(skin::DUELFIELD_CARD_SELF_WINDOW_BACKGROUND_VAL);
		} else if(curcard->location == LOCATION_EXTRA || curcard->location == LOCATION_REMOVED) {
			if(curcard->position & POS_FACEDOWN)
				curstring->setOverrideColor(skin::DUELFIELD_CARD_SELECT_WINDOW_SET_TEXT_VAL);
			if(curcard->controler)
				curstring->setBackgroundColor(skin::DUELFIELD_CARD_OPPONENT_WINDOW_BACKGROUND_VAL);
			else
				curstring->setBackgroundColor(skin::DUELFIELD_CARD_SELF_WINDOW_BACKGROUND_VAL);
		} else {
			if(curcard->controler)
				curstring->setBackgroundColor(skin::DUELFIELD_CARD_OPPONENT_WINDOW_BACKGROUND_VAL);
			else
				curstring->setBackgroundColor(skin::DUELFIELD_CARD_SELF_WINDOW_BACKGROUND_VAL);
		}
		curstring->setVisible(true);
		curstring->setRelativePosition(mainGame->Scale<irr::s32>(static_cast<irr::s32>(startpos + i * 125), 30, static_cast<irr::s32>(startpos + 120 + i * 125), 50));
	}
	if(display_cards.size() <= 5) {
		for(auto i = display_cards.size(); i < 5; ++i) {
			mainGame->btnCardDisplay[i]->setVisible(false);
			mainGame->stDisplayPos[i]->setVisible(false);
		}
		mainGame->scrDisplayList->setPos(0);
		mainGame->scrDisplayList->setVisible(false);
	} else {
		mainGame->scrDisplayList->setVisible(true);
		mainGame->scrDisplayList->setMin(0);
		mainGame->scrDisplayList->setMax(static_cast<irr::s32>(display_cards.size() - 5) * 10 + 9);
		mainGame->scrDisplayList->setPos(0);
	}
	mainGame->btnDisplayOK->setVisible(true);
	mainGame->PopupElement(mainGame->wCardDisplay);
}
void ClientField::ShowSelectOption(uint64_t select_hint, bool should_lock) {
	std::unique_lock<epro::mutex> lock = (should_lock ? std::unique_lock<epro::mutex>(mainGame->gMutex) : std::unique_lock<epro::mutex>());
	selected_option = 0;
	auto count = select_options.size();
	bool quickmode = true;// (count <= 5);
	for(auto option : select_options) {
		if(mainGame->guiFont->getDimensionustring(gDataManager->GetDesc(option, mainGame->dInfo.compat_mode)).Width > 310) {
			quickmode = false;
			break;
		}
	}
	for(size_t i = 0; (i < count) && (i < 5) && quickmode; i++)
		mainGame->btnOption[i]->setText(gDataManager->GetDesc(select_options[i], mainGame->dInfo.compat_mode).data());
	irr::core::recti pos = mainGame->wOptions->getRelativePosition();
	if(count > 5 && quickmode)
		pos.LowerRightCorner.X = pos.UpperLeftCorner.X + mainGame->Scale(375);
	else
		pos.LowerRightCorner.X = pos.UpperLeftCorner.X + mainGame->Scale(350);
	if(quickmode) {
		mainGame->scrOption->setVisible(count > 5);
		mainGame->scrOption->setMax(static_cast<irr::s32>(count - 5));
		mainGame->scrOption->setMin(0);
		mainGame->scrOption->setPos(0);
		mainGame->stOptions->setVisible(false);
		mainGame->btnOptionp->setVisible(false);
		mainGame->btnOptionn->setVisible(false);
		mainGame->btnOptionOK->setVisible(false);
		for(size_t i = 0; i < 5; i++)
			mainGame->btnOption[i]->setVisible(i < count);
		int newheight = mainGame->Scale(30 + 40 * static_cast<uint8_t>((count > 5) ? 5 : count));
		int oldheight = pos.LowerRightCorner.Y - pos.UpperLeftCorner.Y;
		pos.UpperLeftCorner.Y = pos.UpperLeftCorner.Y + (oldheight - newheight) / 2;
		pos.LowerRightCorner.Y = pos.UpperLeftCorner.Y + newheight;
		mainGame->wOptions->setRelativePosition(pos);
	} else {
		mainGame->stOptions->setText(gDataManager->GetDesc(select_options[0], mainGame->dInfo.compat_mode).data());
		mainGame->stOptions->setVisible(true);
		mainGame->btnOptionp->setVisible(false);
		mainGame->btnOptionn->setVisible(count > 1);
		mainGame->btnOptionOK->setVisible(true);
		for(int i = 0; i < 5; i++)
			mainGame->btnOption[i]->setVisible(false);
		pos.LowerRightCorner.Y = pos.UpperLeftCorner.Y + mainGame->Scale(140);
		mainGame->wOptions->setRelativePosition(pos);
	}
	mainGame->wOptions->setText(gDataManager->GetDesc(select_hint ? select_hint : 555, mainGame->dInfo.compat_mode).data());
	mainGame->PopupElement(mainGame->wOptions);
}
void ClientField::ReplaySwap() {
	// Two teams change places; three or four move round by one, so the next team is at the bottom
	auto& info = mainGame->dInfo;
	const int sides = mainGame->Sides();
	auto turned = [sides](int side) { return (side + sides - 1) % sides; };
	auto turn = [sides](auto& per_side) { std::rotate(std::begin(per_side), std::begin(per_side) + 1, std::begin(per_side) + sides); };
	auto reset = [&turned](ClientCard* const& pcard)->void {
		if(pcard) {
			pcard->controler = turned(pcard->controler);
			pcard->UpdateDrawCoordinates(true);
			pcard->is_moving = false;
		}
	};
	auto resetloc = [&reset](const auto& zone)->void {
		for(const auto& pcard : zone)
			reset(pcard);
	};
	turn(deck);
	turn(hand);
	turn(mzone);
	turn(szone);
	turn(grave);
	turn(remove);
	turn(extra);
	turn(extra_p_count);
	turn(skills);
	for(int p = 0; p < MAX_SIDES; ++p) {
		resetloc(deck[p]);
		resetloc(hand[p]);
		resetloc(mzone[p]);
		resetloc(szone[p]);
		resetloc(grave[p]);
		resetloc(remove[p]);
		resetloc(extra[p]);
		reset(skills[p]);
	}
	if(info.IsMulti())
		info.my_team = (info.my_team + 1) % sides; // before anything is laid out again
	resetloc(overlay_cards);
	mainGame->dInfo.isFirst = !mainGame->dInfo.isFirst;
	mainGame->dInfo.isTeam1 = !mainGame->dInfo.isTeam1;
	mainGame->dInfo.isReplaySwapped = !mainGame->dInfo.isReplaySwapped;
	turn(info.lp);
	turn(info.strLP);
	turn(info.current_player);
	turn(info.battle_token);
	turn(info.team_out);
	turn(info.time_left);
	if(info.time_player < sides)
		info.time_player = static_cast<uint8_t>(turned(info.time_player));
	turn(player_desc_hints);
	turn(team_locks);
	turn(side_conditions);
	for(auto& chit : chains) {
		chit.controler = static_cast<uint8_t>(turned(chit.controler));
		chit.UpdateDrawCoordinates();
	}
	disabled_field = (disabled_field >> 16) | ((disabled_field & 0xffff) << (16 * (sides - 1)));
}
bool ClientField::InPile(const ClientCard* pcard, uint8_t pile) {
	return pile > 2 || pcard->duelist == pile;
}
bool ClientField::IsTeamPlay() {
	return (mainGame->dInfo.duel_params & DUEL_TEAM_PLAY) != 0;
}
uint8_t ClientField::BoardDuelist(uint8_t controler) {
	const auto& info = mainGame->dInfo;
	return (controler == 0 && info.team_duelist < 3 && !info.isReplay) ? info.team_duelist : 0;
}
bool ClientField::IsPileCardShown(const ClientCard* pcard) {
	if(!IsTeamPlay() || pcard->duelist > 2 || pcard->is_moving || pcard->aniFrame > 0 || pcard->duelist == BoardDuelist(pcard->controler))
		return true;
	// Someone else's card, held beside the pile while it is revealed
	const auto& zone = pcard->location == LOCATION_DECK ? matManager.getDeck()[pcard->controler] : matManager.getExtra()[pcard->controler];
	return std::abs(pcard->curPos.X - (zone[0].Pos.X + zone[3].Pos.X) / 2) > 0.3f
		|| std::abs(pcard->curPos.Y - (zone[0].Pos.Y + zone[3].Pos.Y) / 2) > 0.3f;
}
std::wstring ClientField::TeamPlayerName(uint8_t controler, uint8_t duelist) {
	const auto& info = mainGame->dInfo;
	std::wstring name;
	if(info.isReplay && !info.IsMulti()) {
		const auto& names = ((controler == 0) == info.isTeam1) ? info.selfnames : info.opponames;
		if(duelist < names.size())
			name = names[duelist];
	} else if(controler == 0 && duelist == info.team_duelist && !info.isReplay)
		return L"You";
	else if(duelist < 3)
		name = info.team_names[mainGame->CoreTeam(controler)][duelist];
	return name.empty() ? epro::format(L"Player {}", duelist + 1) : name;
}
std::wstring ClientField::TeamPileLabel(const std::vector<ClientCard*>& pile) {
	uint8_t last = 0;
	for(const auto* pcard : pile)
		if(pcard && pcard->duelist < 3)
			last = std::max(last, pcard->duelist);
	// Keep a player's place when their pile runs out
	if(!pile.empty() && (!mainGame->dInfo.isReplay || mainGame->dInfo.IsMulti())) {
		const auto size = mainGame->dInfo.team_sizes[mainGame->CoreTeam(static_cast<uint8_t>(pile.front()->controler))];
		if(size > 0 && size <= 3)
			last = std::max<uint8_t>(last, size - 1);
	}
	std::wstring label;
	for(uint8_t d = 0; d <= last; ++d) {
		const auto faceup = pile.empty() || pile.front()->location != LOCATION_EXTRA ? 0 : TeamPileCount(pile, d, true);
		if(d)
			label += L" / ";
		label += faceup ? epro::format(L"{}({})", TeamPileCount(pile, d), faceup) : epro::format(L"{}", TeamPileCount(pile, d));
	}
	return label;
}
uint32_t ClientField::TeamColor(uint8_t duelist) {
	return duelist == 0 ? 0xffe03a3a : duelist == 1 ? 0xff3a78f0 : 0xff3ab04a;
}
size_t ClientField::TeamPileCount(const std::vector<ClientCard*>& pile, uint8_t duelist, bool faceup_only) {
	size_t count = 0;
	for(const auto* pcard : pile)
		if(pcard && pcard->duelist == duelist && (!faceup_only || (pcard->position & POS_FACEUP)))
			++count;
	return count;
}
bool ClientField::IsHandCardShown(const ClientCard* pcard) const {
	const auto& info = mainGame->dInfo;
	// Only our own team's hand is filtered, and only for a team-play duelist (not observers or replays)
	if(!(info.duel_params & DUEL_TEAM_PLAY) || info.team_duelist > 2 || info.isReplay)
		return true;
	if(pcard->location != LOCATION_HAND || pcard->controler != 0)
		return true;
	const uint8_t size = info.team_sizes[mainGame->CoreTeam(0)];
	if(info.team_hand_view == 0)
		return pcard->duelist == info.team_duelist;           // my hand
	if(info.team_hand_view >= size)
		return true;                                          // everyone's
	return pcard->duelist == mainGame->TeamHandViewDuelist(); // one teammate's
}
void ClientField::RefreshAllCards() {
	auto refresh = [](ClientCard* const& pcard) {
		if(pcard) {
			pcard->UpdateDrawCoordinates(true);
			pcard->is_moving = false;
			pcard->refresh_on_stop = false;
			pcard->aniFrame = 0;
		}
	};
	auto refreshloc = [&refresh](const auto& zone) {
		for(const auto& pcard : zone)
			refresh(pcard);
	};
	for(int p = 0; p < MAX_SIDES; ++p) {
		refreshloc(deck[p]);
		refreshloc(hand[p]);
		refreshloc(mzone[p]);
		refreshloc(szone[p]);
		refreshloc(grave[p]);
		refreshloc(remove[p]);
		refreshloc(extra[p]);
		refresh(skills[p]);
	}
	refreshloc(overlay_cards);
	for(auto& chit : chains)
		chit.UpdateDrawCoordinates();
	mainGame->should_refresh_hands = true;
}
void ClientField::GetChainDrawCoordinates(uint8_t controler, uint8_t location, uint32_t sequence, irr::core::vector3df* t) {
	if ((location & (~LOCATION_OVERLAY)) == LOCATION_HAND) {
		if(mainGame->dInfo.IsMulti()) {
			*t = mainGame->SidePoint(controler, 0.0f, mainGame->Sides() == 3 ? 4.2f : 5.4f, 0.15f);
			return;
		}
		t->X = 2.95f;
		t->Y = (controler == 0) ? 3.15f : (-3.15f);
		t->Z = 0.03f;
		return;
	}
	auto PileZ = [&](auto& pile) {
		auto multiplier = mainGame->IsTopdown() ? 1 : pile.size();
		t->Z = multiplier * 0.01f + 0.03f;
	};
	const irr::video::S3DVertex* loc = nullptr;
	switch((location & (~LOCATION_OVERLAY))) {
	case LOCATION_DECK: {
		loc = matManager.getDeck()[controler];
		PileZ(deck[controler]);
		break;
	}
	case LOCATION_MZONE: {
		loc = matManager.vFieldMzone[controler][sequence];
		t->Z = 0.03f;
		break;
	}
	case LOCATION_SZONE: {
		loc = matManager.getSzone()[controler][sequence];
		t->Z = 0.03f;
		break;
	}
	case LOCATION_GRAVE: {
		loc = matManager.getGrave()[controler];
		PileZ(grave[controler]);
		break;
	}
	case LOCATION_REMOVED: {
		loc = matManager.getRemove()[controler];
		PileZ(remove[controler]);
		break;
	}
	case LOCATION_EXTRA: {
		loc = matManager.getExtra()[controler];
		PileZ(extra[controler]);
		break;
	}
	default:
		t->X = 0;
		t->Y = 0;
		t->Z = 0;
		return;
	}
	t->X = (loc[0].Pos.X + loc[3].Pos.X) / 2;
	t->Y = (loc[0].Pos.Y + loc[3].Pos.Y) / 2;
}
static void getCardScreenCoordinates(ClientCard* pcard) {
	irr::core::matrix4 trans = mainGame->camera->getProjectionMatrix();
	trans *= mainGame->camera->getViewMatrix();
	trans *= pcard->mTransform;
	auto transform = [&trans, dim = (mainGame->driver->getCurrentRenderTargetSize() / 2)](irr::core::vector3df vec) {
		irr::f32 transformedPos[4] = { vec.X, vec.Y, vec.Z, 1.0f };

		trans.multiplyWith1x4Matrix(transformedPos);

		if(transformedPos[3] < 0)
			return irr::core::vector2d<irr::s32>(-10000, -10000);

		const irr::f32 zDiv = transformedPos[3] == 0.0f ? 1.0f :
			irr::core::reciprocal(transformedPos[3]);

		return irr::core::vector2d<irr::s32>(
			dim.Width + irr::core::round32(dim.Width * (transformedPos[0] * zDiv)),
			dim.Height - irr::core::round32(dim.Height * (transformedPos[1] * zDiv)));
	};

	const auto& frontmat = (pcard->code && (!mainGame->dInfo.isReplay || !gGameConfig->hideHandsInReplays || pcard->is_public || pcard->is_hovered)) ? matManager.vCardFront : matManager.vCardBack;
	const auto upperleft = transform(frontmat[0].Pos);
	const auto lowerright = transform(frontmat[3].Pos);
	auto& collision = pcard->hand_collision;
	collision = { upperleft, lowerright };
	if(!collision.isValid())
		collision.repair();
	if(mainGame->dInfo.IsMulti()) {
		collision.addInternalPoint(transform(frontmat[1].Pos));
		collision.addInternalPoint(transform(frontmat[2].Pos));
	}
}
void ClientField::RefreshHandHitboxes() {
	for(const auto& _hand : hand)
		for(const auto& pcard : _hand)
			getCardScreenCoordinates(pcard);
}
void ClientField::GetCardDrawCoordinates(ClientCard* pcard, irr::core::vector3df* t, irr::core::vector3df* r, bool setTrans) {
	const int three_columns = mainGame->dInfo.HasFieldFlag(DUEL_3_COLUMNS_FIELD);
	static const irr::core::vector3df facedown{ 0.0f, irr::core::PI, 0.0f };
	static const irr::core::vector3df handfaceup{ -FIELD_ANGLE, 0.0f, 0.0f };
	static const irr::core::vector3df handfacedown{ FIELD_ANGLE, irr::core::PI, 0.0f };
	auto GetMiddleX = [](const Materials::QuadVertex pos)->float {
		return (pos[0].Pos.X + pos[3].Pos.X) / 2.0f;
	};
	auto GetMiddleY = [](const Materials::QuadVertex pos)->float {
		return (pos[0].Pos.Y + pos[3].Pos.Y) / 2.0f;
	};
	if(!pcard->location) return;
	const int& controler = pcard->overlayTarget ? pcard->overlayTarget->controler : pcard->controler;
	const bool multi = mainGame->dInfo.IsMulti();
	const bool topdown = mainGame->IsTopdown();
	// Upright and sideways as the card's own team sees them
	const irr::core::vector3df upright{ 0.0f, 0.0f, mainGame->SideAngle(controler) };
	const irr::core::vector3df sideways{ 0.0f, 0.0f, mainGame->SideAngle(controler) - irr::core::HALF_PI };
	const int& sequence = pcard->sequence;
	const int& location = pcard->location;
	auto GetPos = [&]()->const irr::video::S3DVertex* {
		switch(location) {
		case LOCATION_DECK:		return matManager.getDeck()[controler];
		case LOCATION_MZONE:	return matManager.vFieldMzone[controler][sequence];
		case LOCATION_SZONE:	return matManager.getSzone()[controler][sequence];
		case LOCATION_GRAVE:	return matManager.getGrave()[controler];
		case LOCATION_REMOVED:	return matManager.getRemove()[controler];
		case LOCATION_EXTRA:	return matManager.getExtra()[controler];
		case LOCATION_SKILL:	return matManager.getSkill()[controler];
		case LOCATION_OVERLAY:
			if(!pcard->overlayTarget || controler >= MAX_SIDES)
				return nullptr;
			if(pcard->overlayTarget->location == LOCATION_MZONE)
				return matManager.vFieldMzone[controler][pcard->overlayTarget->sequence];
			if(pcard->overlayTarget->location == LOCATION_SZONE)
				return matManager.getSzone()[controler][pcard->overlayTarget->sequence];
			[[fallthrough]];
		default: return nullptr;
		}
	};

	if(location != LOCATION_HAND) {
		const auto pos = GetPos();
		if(!pos)
			return;
		t->X = GetMiddleX(pos);
		t->Y = GetMiddleY(pos);
		t->Z = 0.01f;
		if(location == LOCATION_MZONE) {
			*r = (pcard->position & POS_DEFENSE) ? sideways : upright;
		} else
			*r = upright;
		if(((location & (LOCATION_GRAVE | LOCATION_OVERLAY)) == 0) && ((location == LOCATION_DECK && deck_reversed == pcard->is_reversed) ||
			(location != LOCATION_DECK && pcard->position & POS_FACEDOWN))) {
			*r += facedown;
			if(location == LOCATION_MZONE && pcard->position & POS_DEFENSE)
				r->Y = irr::core::PI + 0.001f;
		}
		// Team play: Deck/Extra Deck cards stack by duelist (only one duelist's pile is drawn)
		const bool team_pile = IsTeamPlay() && (location & (LOCATION_DECK | LOCATION_EXTRA)) && pcard->duelist < 3;
		switch(location) {
			case LOCATION_DECK:
			case LOCATION_GRAVE:
			case LOCATION_REMOVED:
			case LOCATION_EXTRA:
			case LOCATION_SKILL: {
				if(!topdown) {
					size_t height = sequence;
					if(team_pile) {
						const auto& pile = location == LOCATION_DECK ? deck[controler] : extra[controler];
						height = 0;
						for(size_t i = 0; i < pile.size() && i < static_cast<size_t>(sequence); ++i)
							if(pile[i] && pile[i]->duelist == pcard->duelist)
								++height;
					}
					t->Z += 0.01f * height;
				}
				break;
			}
			case LOCATION_OVERLAY: {
				if(multi) {
					*t += mainGame->SideOffset(controler, -0.12f + 0.06f * sequence, 0.06f);
					t->Z = 0.005f + pcard->sequence * 0.0001f;
				} else if(controler == 0)
					*t = { t->X - 0.12f + 0.06f * sequence, t->Y + 0.06f, 0.005f + pcard->sequence * 0.0001f };
				else
					*t = { t->X + 0.12f - 0.06f * sequence, t->Y - 0.06f, 0.005f + pcard->sequence * 0.0001f };
				break;
			}
		}
	} else {
		auto ShouldCardShow = [pcard] {
			return pcard->code && (!mainGame->dInfo.isReplay || !gGameConfig->hideHandsInReplays || pcard->is_public || pcard->is_hovered);
		};
		auto SetHoverState = [&] {
			if(!pcard->is_hovered)
				return;
			if(gGameConfig->topdown_view) {
				if(controler == 0)
					t->Y -= 0.2f;
				else
					t->Y += 0.2f;
				return;
			}
			t->Y -= 0.16f;
			t->Z += 0.656f - 0.5f;
		};
		auto count = hand[controler].size();
		// Team play: only shown cards take a slot. Duelist 0's cards come first, then duelist 1's,
		// then duelist 2's, so with every hand shown each hand is its own group.
		size_t hand_slot = sequence;
		if(mainGame->dInfo.duel_params & DUEL_TEAM_PLAY) {
			size_t shown = 0, before = 0;
			for(auto* hcard : hand[controler]) {
				if(!IsHandCardShown(hcard))
					continue;
				++shown;
				if(hcard->duelist < pcard->duelist || (hcard->duelist == pcard->duelist && hcard->sequence < pcard->sequence))
					++before;
			}
			count = std::max<size_t>(shown, 1);
			hand_slot = before;
		}
		if(multi) {
			// Behind the Spell & Trap Zones, as wide as them at most (with four teams the phase buttons are next to one)
			const float step = count > 1 ? std::min(0.8f, (mainGame->Sides() == 3 ? 4.8f : 4.0f) / (count - 1)) : 0.0f;
			const float x = step * (static_cast<float>(hand_slot) - (count - 1) / 2.0f);
			const float y = (mainGame->Sides() == 3 ? 4.72f : 5.92f) - (pcard->is_hovered ? 0.2f : 0.0f);
			*t = mainGame->SidePoint(controler, x, y, 0.1f + 0.001f * hand_slot);
			*r = upright;
			if(!ShouldCardShow())
				*r += facedown;
		} else {
		const size_t max = (6 - gGameConfig->topdown_view - three_columns * 2);
		const float xoff1 = (5.5f - 0.8f * count) / 2.0f + hand_slot * (gGameConfig->topdown_view ? 0.73f : 0.8f);
		float val = three_columns ? 2.4f : 4.0f;
		if(gGameConfig->topdown_view)
			val -= 0.35f;
		float xoff2 = (hand_slot * val) / (count - 1);
		if(three_columns) xoff2 += 0.8f;
		auto SetXCoord = [&] {
			if(controler == 0) {
				if(count <= max)
					t->X = 1.55f + xoff1;
				else
					t->X = 1.9f + xoff2;
			} else {
				if(count <= max)
					t->X = 6.25f - xoff1;
				else
					t->X = 5.9f - xoff2;
				if(gGameConfig->topdown_view)
					t->X -= 0.378f;
			}
			if(gGameConfig->topdown_view)
				t->X += 0.3f;
		};
		auto SetYCoord = [&] {
			if(gGameConfig->topdown_view) {
				static constexpr auto base_y = 2.5f;
				if(controler == 0)
					t->Y = base_y;
				else
					t->Y = base_y * -1.0f;
				return;
			}
			if(controler == 0)
				t->Y = 4.0f;
			else
				t->Y = -3.4f;

		};
		const float zoff1 = gGameConfig->topdown_view ? 3.0f : 0.5f;
		const float zoff2 = (controler == 0) ? (0.001f * hand_slot) : (-0.001f * hand_slot);
		SetXCoord();
		SetYCoord();
		t->Z = zoff1 + zoff2;
		SetHoverState();
		if(gGameConfig->topdown_view) {
			if(controler == 0)
				*r = upright;
			else
				*r = upright;
		}
		if(!ShouldCardShow()) {
			if(gGameConfig->topdown_view)
				*r += facedown;
			else
				*r = handfacedown;
		} else if(!gGameConfig->topdown_view)
			*r = handfaceup;
		}
	}
	if(setTrans) {
		pcard->mTransform.setTranslation(*t);
		pcard->mTransform.setRotationRadians(*r);
		if(pcard->location == LOCATION_HAND && !pcard->is_hovered)
			getCardScreenCoordinates(pcard);
	}
}
void ClientField::MoveCard(ClientCard* pcard, float frame) {
	float milliseconds = frame * 1000.0f / 60.0f;
	irr::core::vector3df trans = pcard->curPos;
	irr::core::vector3df rot = pcard->curRot;
	GetCardDrawCoordinates(pcard, &trans, &rot);
	pcard->dPos = (trans - pcard->curPos) / milliseconds;
	float diff = rot.X - pcard->curRot.X;
	while (diff < 0) diff += irr::core::PI * 2;
	while (diff > irr::core::PI * 2)
		diff -= irr::core::PI * 2;
	if (diff < irr::core::PI)
		pcard->dRot.X = diff / milliseconds;
	else
		pcard->dRot.X = -(irr::core::PI * 2 - diff) / milliseconds;
	diff = rot.Y - pcard->curRot.Y;
	while (diff < 0) diff += irr::core::PI * 2;
	while (diff > irr::core::PI * 2) diff -= irr::core::PI * 2;
	if (diff < irr::core::PI)
		pcard->dRot.Y = diff / milliseconds;
	else
		pcard->dRot.Y = -(irr::core::PI * 2 - diff) / milliseconds;
	diff = rot.Z - pcard->curRot.Z;
	while (diff < 0) diff += irr::core::PI * 2;
	while (diff > irr::core::PI * 2) diff -= irr::core::PI * 2;
	if (diff < irr::core::PI)
		pcard->dRot.Z = diff / milliseconds;
	else
		pcard->dRot.Z = -(irr::core::PI * 2 - diff) / milliseconds;
	pcard->is_moving = true;
	pcard->refresh_on_stop = true;
	pcard->aniFrame = milliseconds;
}
void ClientField::FadeCard(ClientCard* pcard, float alpha, float frame) {
	float milliseconds = frame * 1000.0f / 60.0f;
	pcard->dAlpha = (alpha - pcard->curAlpha) / milliseconds;
	pcard->is_fading = true;
	pcard->aniFrame = milliseconds;
}
bool ClientField::ShowSelectSum() {
	if(CheckSelectSum()) {
		if(selectsum_cards.size() == 0 || selectable_cards.size() == 0) {
			SetResponseSelectedCards();
			ShowCancelOrFinishButton(0);
			DuelClient::SendResponse();
			return true;
		} else {
			select_ready = true;
		}
	} else
		select_ready = false;
	bool panelmode = false;
	for (auto& card : selectable_cards) {
		if (card->location & (LOCATION_DECK+LOCATION_EXTRA+LOCATION_GRAVE+LOCATION_REMOVED+LOCATION_OVERLAY)) {
			panelmode = true;
			break;
		}
	}
	mainGame->wCardSelect->setVisible(false);
	mainGame->stCardListTip->setVisible(false);
	if(panelmode) {
		mainGame->dField.ShowSelectCard(select_ready);
	}
	mainGame->stHintMsg->setVisible(!panelmode);
	if (select_ready) {
		ShowCancelOrFinishButton(2);
	} else {
		ShowCancelOrFinishButton(0);
	}
	return false;
}
bool ClientField::CheckSelectSum() {
	std::set<ClientCard*> selable;
	for(auto& card : selectsum_all) {
		card->is_selectable = false;
		card->is_selected = false;
		selable.insert(card);
	}
	for(auto& card : must_select_cards) {
		card->is_selectable = true;
		card->is_selected = true;
		selable.erase(card);
	}
	for(auto& card : selected_cards) {
		card->is_selectable = true;
		card->is_selected = true;
		selable.erase(card);
	}
	selected_cards.insert(selected_cards.end(), must_select_cards.begin(), must_select_cards.end());
	selectsum_cards.clear();
	for(auto& card : selectable_cards) {
		SetShowMark(card, false);
	}
	mainGame->stCardListTip->setVisible(false);
	if (select_mode == 0) {
		bool ret = check_sel_sum_s(selable, 0, select_sumval);
		selectable_cards.clear();
		std::sort(mainGame->dField.must_select_cards.begin(), mainGame->dField.must_select_cards.end(), ClientCard::client_card_sort);
		for(auto& card : must_select_cards) {
			card->is_selectable = true;
			selectable_cards.push_back(card);
			auto it = std::find(selected_cards.begin(), selected_cards.end(), card);
			if (it != selected_cards.end())
				selected_cards.erase(it);
		}
		std::sort(mainGame->dField.selected_cards.begin(), mainGame->dField.selected_cards.end(), ClientCard::client_card_sort);
		for(auto& card : selected_cards) {
			card->is_selectable = true;
			selectable_cards.push_back(card);
		}
		std::vector<ClientCard*> tmp(selectsum_cards.begin(), selectsum_cards.end());
		std::sort(tmp.begin(), tmp.end(), ClientCard::client_card_sort);
		for(auto& card : tmp) {
			card->is_selectable = true;
			selectable_cards.push_back(card);
		}
		return ret;
	} else {
		int mm = -1, mx = -1;
		uint32_t max = 0, sumc = 0;
		bool ret = false;
		for (auto sit = selected_cards.begin(); sit != selected_cards.end(); ++sit) {
			int op1 = (*sit)->opParam & 0xffff;
			int op2 = (*sit)->opParam >> 16;
			int opmin = (op2 > 0 && op1 > op2) ? op2 : op1;
			int opmax = op2 > op1 ? op2 : op1;
			if (mm == -1 || opmin < mm)
				mm = opmin;
			if (mx == -1 || opmax < mx)
				mx = opmax;
			sumc += opmin;
			max += opmax;
		}
		if (select_sumval <= sumc) {
			for (auto& card : must_select_cards) {
				auto it = std::find(selected_cards.begin(), selected_cards.end(), card);
				if (it != selected_cards.end())
					selected_cards.erase(it);
			}
			return true;
		}
		if (select_sumval <= max && select_sumval > max - mx)
			ret = true;
		for(auto sit = selable.begin(); sit != selable.end(); ++sit) {
			uint16_t op1 = (*sit)->opParam & 0xffff;
			uint16_t op2 = ((*sit)->opParam >> 16) & 0xffff;
			uint16_t m = op1;
			uint32_t sums = sumc;
			sums += m;
			int ms = mm;
			if (ms == -1 || m < ms)
				ms = m;
			if (sums >= select_sumval) {
				if (sums - ms < select_sumval)
					selectsum_cards.insert(*sit);
			} else {
				std::set<ClientCard*> left(selable);
				left.erase(*sit);
				if (check_min(left, left.begin(), select_sumval - sums, select_sumval - sums + ms - 1))
					selectsum_cards.insert(*sit);
			}
			if (op2 == 0)
				continue;
			m = op2;
			sums = sumc;
			sums += m;
			ms = mm;
			if (ms == -1 || m < ms)
				ms = m;
			if (sums >= select_sumval) {
				if (sums - ms < select_sumval)
					selectsum_cards.insert(*sit);
			} else {
				std::set<ClientCard*> left(selable);
				left.erase(*sit);
				if (check_min(left, left.begin(), select_sumval - sums, select_sumval - sums + ms - 1))
					selectsum_cards.insert(*sit);
			}
		}
		selectable_cards.clear();
		std::sort(must_select_cards.begin(), must_select_cards.end(), ClientCard::client_card_sort);
		for(auto& card : must_select_cards) {
			card->is_selectable = true;
			selectable_cards.push_back(card);
			auto it = std::find(selected_cards.begin(), selected_cards.end(), card);
			if (it != selected_cards.end())
				selected_cards.erase(it);
		}
		std::sort(selected_cards.begin(), selected_cards.end(), ClientCard::client_card_sort);
		for(auto& card : selected_cards) {
			card->is_selectable = true;
			selectable_cards.push_back(card);
		}
		std::vector<ClientCard*> tmp(selectsum_cards.begin(), selectsum_cards.end());
		std::sort(tmp.begin(), tmp.end(), ClientCard::client_card_sort);
		for(auto& card : tmp) {
			card->is_selectable = true;
			selectable_cards.push_back(card);
		}
		return ret;
	}
}
void ClientField::ShowSelectRace(uint64_t race) {
	uint64_t filter = 0x1;
	auto selected = 0;
	for(auto i = 0u; i < sizeofarr(mainGame->chkRace); ++i, filter <<= 1) {
		auto* checkBox = mainGame->chkRace[i];
		checkBox->setChecked(false);
		auto checked = (filter & race) != 0;
		checkBox->setVisible(checked);
		if(checked) {
			checkBox->setRelativePosition(mainGame->Scale<irr::s32>(10 + (selected % 3) * 120, (selected / 3) * 25, 150 + (selected % 3) * 120, 25 + (selected / 3) * 25));
			++selected;
		}
	}
}
bool ClientField::check_min(const std::set<ClientCard*>& left, std::set<ClientCard*>::const_iterator index, int min, int max) {
	if (index == left.end())
		return false;
	int op1 = (*index)->opParam & 0xffff;
	int op2 = (*index)->opParam >> 16;
	int m = (op2 > 0 && op1 > op2) ? op2 : op1;
	if (m >= min && m <= max)
		return true;
	++index;
	return (min > m && check_min(left, index, min - m, max - m))
	        || check_min(left, index, min, max);
}
bool ClientField::check_sel_sum_s(const std::set<ClientCard*>& left, size_t index, int acc) {
	if (acc < 0)
		return false;
	if (index == selected_cards.size()) {
		if (acc == 0) {
			uint32_t count = static_cast<uint32_t>(selected_cards.size()) - must_select_count;
			return count >= select_min && count <= select_max;
		}
		check_sel_sum_t(left, acc);
		return false;
	}
	auto l = selected_cards[index]->opParam;
	int l1 = l & 0xffff;
	int l2 = l >> 16;
	bool res1 = false, res2 = false;
	res1 = check_sel_sum_s(left, index + 1, acc - l1);
	if (l2 > 0)
		res2 = check_sel_sum_s(left, index + 1, acc - l2);
	return res1 || res2;
}
void ClientField::check_sel_sum_t(const std::set<ClientCard*>& left, int acc) {
	uint32_t count = static_cast<uint32_t>(selected_cards.size()) + 1 - must_select_count;
	for (auto sit = left.begin(); sit != left.end(); ++sit) {
		if (selectsum_cards.find(*sit) != selectsum_cards.end())
			continue;
		std::set<ClientCard*> testlist(left);
		testlist.erase(*sit);
		auto l = (*sit)->opParam;
		int l1 = l & 0xffff;
		int l2 = l >> 16;
		if (check_sum(testlist.begin(), testlist.end(), acc - l1, count)
		        || (l2 > 0 && check_sum(testlist.begin(), testlist.end(), acc - l2, count))) {
			selectsum_cards.insert(*sit);
		}
	}
}
bool ClientField::check_sum(std::set<ClientCard*>::const_iterator index, std::set<ClientCard*>::const_iterator end, int acc, uint32_t count) {
	if (acc == 0)
		return count >= select_min && count <= select_max;
	if (acc < 0 || index == end)
		return false;
	int l = (*index)->opParam;
	int l1 = l & 0xffff;
	int l2 = l >> 16;
	if ((l1 == acc || (l2 > 0 && l2 == acc)) && (count + 1 >= select_min) && (count + 1 <= select_max))
		return true;
	++index;
	return (acc > l1 && check_sum(index, end, acc - l1, count + 1))
	       || (l2 > 0 && acc > l2 && check_sum(index, end, acc - l2, count + 1))
	       || check_sum(index, end, acc, count);
}
size_t ClientField::UpdateDeclarableList(bool refresh) {
	CardDataM* cd = nullptr;
	auto check_code = [&, cards_end = gDataManager->cards.end()](uint32_t trycode) -> bool {
		const auto it = gDataManager->cards.find(trycode);
		cd = nullptr;
		if(it != cards_end && DataManager::IsCardDeclarable(&it->second._data, declare_opcodes, mainGame->dInfo.compat_mode))
			cd = &it->second;
		return cd;
	};
	auto ptext = mainGame->ebANCard->getText();
	if(ptext[0] == 0 && !refresh) {
		std::vector<uint32_t> cache;
		cache.swap(ancard);
		int sel = mainGame->lstANCard->getSelected();
		uint32_t selcode = (sel == -1) ? 0 : cache[sel];
		mainGame->lstANCard->clear();
		for(const auto& trycode : cache) {
			if(check_code(trycode)) {
				ancard.push_back(trycode);
				auto idx = mainGame->lstANCard->addItem(cd->GetStrings().name.data());
				if(trycode == selcode)
					mainGame->lstANCard->setSelected(idx);
			}
		}
		if(ancard.size() > 0)
			return ancard.size();
	}
	if(check_code(BufferIO::GetVal(ptext))) {
		mainGame->lstANCard->clear();
		mainGame->lstANCard->addItem(cd->GetStrings().name.data());
		ancard = { cd->_data.code };
		return ancard.size();
	}
	const auto pname = Utils::ToUpperNoAccents(ptext);
	mainGame->lstANCard->clear();
	ancard.clear();
	for(const auto& card : gDataManager->cards) {
		const auto& strings = card.second.GetStrings();
		const auto& name = strings.uppercase_name;
		if(name.find(pname) != std::wstring::npos) {
			if(DataManager::IsCardDeclarable(&card.second._data, declare_opcodes, mainGame->dInfo.compat_mode)) {
				if(pname == name) { //exact match
					mainGame->lstANCard->insertItem(0, strings.name.data(), -1);
					ancard.insert(ancard.begin(), card.first);
				} else {
					mainGame->lstANCard->addItem(strings.name.data());
					ancard.push_back(card.first);
				}
			}
		}
	}
	return ancard.size();
}
void ChainInfo::UpdateDrawCoordinates() {
	mainGame->dField.GetChainDrawCoordinates(controler, location, sequence, &chain_pos);
}
// Team play: does the card belong to a duelist who is under a restriction?
bool ClientField::IsTeamLocked(const ClientCard* pcard) const {
	if(!IsTeamPlay() || !pcard || pcard->controler >= MAX_SIDES || pcard->duelist > 2
	   || !(pcard->location & (LOCATION_HAND | LOCATION_MZONE | LOCATION_EXTRA)))
		return false;
	// An opponent's face-down monster doesn't reveal whose it is
	if(pcard->location == LOCATION_MZONE && !(pcard->position & POS_FACEUP) && pcard->controler != 0)
		return false;
	for(const auto& lock : team_locks[pcard->controler][pcard->duelist]) {
		if(std::get<0>(lock.first))
			return true;
	}
	return false;
}
// The restrictions on that duelist, one per line: their text if the card gives one, else the card's name
std::wstring ClientField::TeamLockText(const ClientCard* pcard) const {
	return IsTeamLocked(pcard) ? TeamLockText(pcard->controler, pcard->duelist) : std::wstring();
}
std::wstring ClientField::TeamLockText(uint8_t side, uint8_t duelist) const {
	std::wstring text;
	const auto& locks = team_locks[side][duelist];
	std::set<uint32_t> cards;
	for(const auto& lock : locks) {
		if(std::get<0>(lock.first))
			cards.insert(std::get<1>(lock.first));
	}
	if(cards.empty())
		return text;
	text = epro::format(L"\nLocked: {}", TeamPlayerName(side, duelist));
	for(const auto code : cards) {
		const std::wstring name(gDataManager->GetName(code));
		std::set<std::wstring> lines;
		for(const auto& lock : locks) {
			if(std::get<1>(lock.first) == code && std::get<2>(lock.first) != 0)
				lines.emplace(gDataManager->GetDesc(std::get<2>(lock.first), mainGame->dInfo.compat_mode));
		}
		if(lines.empty())
			text.append(epro::format(L"\n- {}", name));
		for(const auto& line : lines)
			text.append(epro::format(L"\n- {}: {}", name, line));
	}
	return text;
}

// Shown when the mouse is over a team's name: its attack on the board and everything it is subject to
std::wstring ClientField::SideInfoText(uint8_t side) const {
	std::wstring text;
	int64_t attack = 0;
	int attackers = 0;
	for(const auto* pcard : mzone[side]) {
		if(!pcard || !(pcard->position & POS_FACEUP_ATTACK))
			continue;
		++attackers;
		attack += std::max(0, pcard->attack);
	}
	text = epro::format(L"\nTotal ATK: {} ({} in Attack Position)", attack, attackers);
	if(!IsTeamPlay()) {
		for(const auto& hint : player_desc_hints[side])
			text.append(epro::format(L"\n*{}", gDataManager->GetDesc(hint.first, mainGame->dInfo.compat_mode)));
		return text;
	}
	// In the order of field::announce_conditions
	static constexpr const wchar_t* KINDS[] = { L"", L"Special Summons", L"Normal Summons", L"Setting monsters", L"Flip Summons", L"Setting Spells/Traps",
		L"activating cards and effects", L"drawing", L"adding cards to the hand", L"banishing", L"attacks", L"Battle Phase", L"Main Phase 2",
		L"Draw Phase", L"Main Phase 1", L"next turn", L"effect damage", L"battle damage", L"cards sent to the Graveyard", L"number of Special Summons",
		L"hand size limit", L"Tributing", L"activating effects of some cards", L"card effects", L"gaining LP", L"direct attacks" };
	std::set<std::wstring> lines;
	std::wstring single;
	for(uint8_t duelist = 0; duelist < 3; ++duelist)
		single.append(TeamLockText(side, duelist));
	for(const auto& hint : player_desc_hints[side])
		lines.emplace(gDataManager->GetDesc(hint.first, mainGame->dInfo.compat_mode));
	std::wstring whole;
	for(const auto& line : lines) {
		if(single.find(line) == std::wstring::npos)
			whole.append(epro::format(L"\n- {}", line));
	}
	std::set<std::wstring> conditions;
	for(const auto& condition : side_conditions[side]) {
		const std::wstring name(gDataManager->GetName(std::get<0>(condition)));
		const auto kind = std::get<1>(condition) & 0x7f;
		const bool in_part = (std::get<1>(condition) & 0x80) != 0;
		if(kind == 0 || kind >= static_cast<int>(sizeofarr(KINDS)))
			continue;
		const wchar_t* how = L"not possible";
		if(kind == 11 || kind == 12 || kind == 13 || kind == 14 || kind == 15)
			how = L"skipped";
		else if(kind == 18)
			how = L"go somewhere else instead";
		else if(kind == 19)
			how = L"limited";
		else if(kind == 23)
			how = L"negated";
		else if(kind == 16 || kind == 17 || kind == 20 || kind == 24)
			how = L"changed";
		conditions.insert(epro::format(L"\n- {}: {} {}{}", name, KINDS[kind], how, in_part ? L" (for some cards)" : L""));
	}
	for(const auto& condition : conditions)
		whole.append(condition);
	if(whole.empty() && single.empty())
		text.append(L"\nNo restrictions");
	else if(!whole.empty())
		text.append(L"\nIn effect:").append(whole);
	return text.append(single);
}

}
