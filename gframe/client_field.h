#ifndef CLIENT_FIELD_H
#define CLIENT_FIELD_H

#include <vector>
#include <set>
#include <array>
#include <map>
#include <string>
#include <tuple>
#include <IEventReceiver.h>
#include <vector3d.h>
#include <vector2d.h>

namespace ygo {

class ClientCard;

struct ChainInfo {
	irr::core::vector3df chain_pos;
	ClientCard* chain_card;
	uint32_t code;
	uint64_t desc;
	uint8_t controler;
	uint8_t location;
	uint32_t sequence;
	bool solved;
	std::set<ClientCard*> target;
	void UpdateDrawCoordinates();
};

class ClientField final : public irr::IEventReceiver {
public:
	// Ours, then every other team in turn order (two unless three or four teams play)
	static constexpr int MAX_SIDES = 4;
	std::vector<ClientCard*> deck[MAX_SIDES];
	std::vector<ClientCard*> hand[MAX_SIDES];
	std::vector<ClientCard*> mzone[MAX_SIDES];
	std::vector<ClientCard*> szone[MAX_SIDES];
	std::vector<ClientCard*> grave[MAX_SIDES];
	std::vector<ClientCard*> remove[MAX_SIDES];
	std::vector<ClientCard*> extra[MAX_SIDES];
	std::vector<ClientCard*> limbo_temp;
	std::set<ClientCard*> overlay_cards;
	std::vector<ClientCard*> summonable_cards;
	std::vector<ClientCard*> spsummonable_cards;
	std::vector<ClientCard*> msetable_cards;
	std::vector<ClientCard*> ssetable_cards;
	std::vector<ClientCard*> reposable_cards;
	std::vector<ClientCard*> activatable_cards;
	std::vector<ClientCard*> attackable_cards;
	std::vector<ClientCard*> conti_cards;
	ClientCard* skills[MAX_SIDES];
	std::vector<std::pair<uint64_t, uint8_t>> activatable_descs;
	std::vector<uint64_t> select_options;
	std::vector<ChainInfo> chains;
	int extra_p_count[MAX_SIDES];

	size_t selected_option;
	ClientCard* attacker;
	ClientCard* attack_target;
	// 16 bits per side: Monster Zones 0-6, Spell & Trap Zones 8-15
	uint64_t disabled_field;
	uint64_t selectable_field;
	uint64_t selected_field;
	static uint64_t ZoneFlag(uint8_t side, uint8_t location, uint32_t sequence);
	// The same Extra Monster Zone as the team across numbers it
	static uint64_t SharedZoneFlag(uint8_t side, uint32_t sequence);
	// Three or four teams: a team is out, so everything it still had is gone
	void RemoveTeam(uint8_t side);
	// Drop every reference to a card that is about to be deleted
	void ForgetCard(ClientCard* pcard);
	// Close the pile being looked through: always, or only if this card is in it
	void CloseCardDisplay();
	void CloseCardDisplayWith(const ClientCard* pcard);
	// Delete the temporary cards of a prompt; its window may still be fading out with them
	void DeleteLimboCards();
	// Answer to a zone prompt: { team, location, sequence } for every zone in the mask
	static std::vector<uint8_t> ZoneAnswer(uint64_t zones);
	uint32_t select_min;
	uint32_t select_max;
	uint32_t must_select_count;
	uint32_t select_sumval;
	uint8_t select_mode;
	bool select_cancelable;
	bool select_ready;
	uint8_t announce_count;
	uint16_t select_counter_count;
	uint16_t select_counter_type;
	std::vector<ClientCard*> queued_panel_confirm_cards;
	std::vector<ClientCard*> selectable_cards;
	std::vector<ClientCard*> selected_cards;
	std::vector<ClientCard*> must_select_cards;
	std::set<ClientCard*> selectsum_cards;
	std::vector<ClientCard*> selectsum_all;
	std::vector<uint64_t> declare_opcodes;
	std::vector<ClientCard*> display_cards;
	std::vector<int> sort_list;
	std::map<uint64_t, int> player_desc_hints[MAX_SIDES];
	// Team play: restrictions binding one duelist ("you cannot Special Summon this turn..."), counted
	// by [local team][duelist]: { is a restriction (else: only its text), card code, text }
	std::array<std::map<std::tuple<bool, uint32_t, uint64_t>, int>, 3> team_locks[MAX_SIDES];
	// Team play: what a whole team is subject to: card, kind (field::announce_conditions), text
	std::set<std::tuple<uint32_t, uint8_t, uint64_t>> side_conditions[MAX_SIDES];
	bool IsTeamLocked(const ClientCard* pcard) const;
	std::wstring TeamLockText(const ClientCard* pcard) const;
	std::wstring TeamLockText(uint8_t side, uint8_t duelist) const;
	std::wstring SideInfoText(uint8_t side) const;
	bool grave_act[MAX_SIDES];
	bool remove_act[MAX_SIDES];
	bool deck_act[MAX_SIDES];
	bool extra_act[MAX_SIDES];
	bool pzone_act[MAX_SIDES];
	bool conti_act;
	bool chain_forced;
	ChainInfo current_chain;
	bool last_chain;
	bool deck_reversed;
	bool conti_selecting;

	ClientField();
	void Clear();
	void Initial(uint8_t player, uint32_t deckc, uint32_t extrac);
	std::vector<ClientCard*>* GetList(uint8_t location, uint8_t controler);
	ClientCard* GetCard(uint8_t controler, uint8_t location, size_t sequence, size_t sub_seq = 0);
	void AddCard(ClientCard* pcard, uint8_t controler, uint8_t location, uint32_t sequence);
	ClientCard* RemoveCard(uint8_t controler, uint8_t location, uint32_t sequence);
	void UpdateCard(uint8_t controler, uint8_t location, uint32_t sequence, const uint8_t* data, uint32_t len = 0);
	void UpdateFieldCard(uint8_t controler, uint8_t location, const uint8_t* data, uint32_t len = 0);
	void ClearCommandFlag();
	void ClearSelect();
	void ClearChainSelect();
	// Forget every mark an earlier prompt left on any card or pile (glow, outline, available actions)
	void ClearPromptMarks();
	void ShowSelectCard(bool buttonok = false, bool chain = false);
	void ShowChainCard();
	void ShowLocationCard();
	void ShowSelectOption(uint64_t select_hint = 0, bool should_lock = true);
	void ReplaySwap();
	void RefreshAllCards();
	// Team play: whether a hand card is shown under this client's hand view toggle
	bool IsHandCardShown(const ClientCard* pcard) const;
	// Team play: every duelist has a Deck and Extra Deck, but the board shows one pile per team, in
	// the usual zone: our own for our team, the first duelist's for a team we are not in. Clicking it
	// lists the team's players, to open any of theirs.
	static bool IsTeamPlay();
	static uint8_t BoardDuelist(uint8_t controler);
	// Whether a Deck/Extra Deck card is drawn: the board pile, and any card being revealed or moved
	static bool IsPileCardShown(const ClientCard* pcard);
	static std::wstring TeamPlayerName(uint8_t controler, uint8_t duelist);
	// "15 / 12 / 15": each duelist's count, in player order (face-up cards in brackets)
	static std::wstring TeamPileLabel(const std::vector<ClientCard*>& pile);
	void ClickTeamPile(int x, int y);
	void OpenTeamPile(uint8_t duelist, bool picked);
	static uint32_t TeamColor(uint8_t duelist); // ARGB
	static size_t TeamPileCount(const std::vector<ClientCard*>& pile, uint8_t duelist, bool faceup_only = false);
	void RefreshHandHitboxes();

	void GetChainDrawCoordinates(uint8_t controler, uint8_t location, uint32_t sequence, irr::core::vector3df* t);
	void GetCardDrawCoordinates(ClientCard* pcard, irr::core::vector3df* t, irr::core::vector3df* r, bool setTrans = false);
	void MoveCard(ClientCard* pcard, float frame);
	void FadeCard(ClientCard* pcard, float alpha, float frame);
	bool ShowSelectSum();
	bool CheckSelectSum();
	void ShowSelectRace(uint64_t race);
	bool check_min(const std::set<ClientCard*>& left, std::set<ClientCard*>::const_iterator index, int min, int max);
	bool check_sel_sum_s(const std::set<ClientCard*>& left, size_t index, int acc);
	void check_sel_sum_t(const std::set<ClientCard*>& left, int acc);
	bool check_sum(std::set<ClientCard*>::const_iterator index, std::set<ClientCard*>::const_iterator end, int acc, uint32_t count);

	size_t UpdateDeclarableList(bool refresh = false);

	irr::gui::IGUIElement* panel;
	std::vector<uint32_t> ancard;
	uint8_t hovered_controler;
	uint16_t hovered_location;
	uint32_t hovered_sequence;
	// Team play: which duelist's Deck/Extra Deck pile is hovered / was clicked (0xff: not a team pile)
	uint8_t hovered_pile_duelist{ 0xff };
	// Team play: the player list opened from a pile: whose pile each button opens, and where it was clicked
	uint8_t pile_menu_duelist[3]{};
	irr::core::vector2di pile_menu_pos;
	// The open command menu came from a pile: it stays until used or clicked away from
	bool pile_menu_open{ false };
	uint8_t command_pile_duelist{ 0xff };
	static bool InPile(const ClientCard* pcard, uint8_t pile);
	uint8_t command_controler;
	uint16_t command_location;
	uint32_t command_sequence;
	ClientCard* hovered_card;
	uint8_t hovered_player;
	ClientCard* clicked_card;
	ClientCard* command_card;
	ClientCard* highlighting_card;
	uint16_t list_command;

	bool OnEvent(const irr::SEvent& event) override;
	bool OnBoardViewEvent(const irr::SEvent& event);
	int board_drag{ 0 }; // three or four teams: 1 with the left button down on the board, 2 once it moves the board, 3 with the middle button
	irr::core::vector2di board_drag_pos;
	bool OnCommonEvent(const irr::SEvent& event, bool& stopPropagation);
	void GetHoverField(const irr::core::vector2d<irr::s32>& mouse);
	void GetMultiHoverField(const irr::core::vector2d<irr::s32>& mouse);
	void ShowMenu(int flag, int x, int y);
	void UpdateChainButtons(irr::gui::IGUIElement* caller = nullptr);
	void ShowCancelOrFinishButton(int buttonOp);
	void SetShowMark(ClientCard* pcard, bool enable);
	void ShowCardInfoInList(ClientCard* pcard, irr::gui::IGUIElement* element, irr::gui::IGUIElement* parent);
	void SetResponseSelectedCards() const;
	void SetResponseSelectedOption() const;
	void CancelOrFinish();
	void ShowPileDisplayCards(int location, int player);
	void SendRPSResult(uint8_t i);
};

}

#define LOCATION_SKILL   0x400

#endif //CLIENT_FIELD_H
