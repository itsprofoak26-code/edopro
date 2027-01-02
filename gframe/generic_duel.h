#ifndef GENERIC_DUEL_H
#define GENERIC_DUEL_H

#include <cstdint>
#include <list>
#include <set>
#include <type_traits>
#include "config.h"
#include "network.h"
#include "replay.h"
#include "deck_manager.h"

namespace ygo {

class GenericDuel final : public DuelMode {
public:
	GenericDuel(int team1 = 1, int team2 = 1, bool relay = false, int best_of = 0, int teams = 0);
	~GenericDuel() override;
	void Chat(DuelPlayer* dp, void* pdata, int len) override;
	void JoinGame(DuelPlayer* dp, CTOS_JoinGame* pkt, bool is_creator) override;
	void LeaveGame(DuelPlayer* dp) override;
	void ToDuelist(DuelPlayer* dp) override;
	void ToObserver(DuelPlayer* dp) override;
	void PlayerReady(DuelPlayer* dp, bool ready) override;
	void PlayerKick(DuelPlayer* dp, uint8_t pos) override;
	void UpdateDeck(DuelPlayer* dp, void* pdata, uint32_t len) override;
	void StartDuel(DuelPlayer* dp) override;
	void HandResult(DuelPlayer* dp, uint8_t res) override;
	void RematchResult(DuelPlayer* dp, uint8_t rematch) override;
	void TPResult(DuelPlayer* dp, uint8_t tp) override;
	void Process() override;
	void Surrender(DuelPlayer* dp) override;
	int Analyze(CoreUtils::Packet packet) override;
	void GetResponse(DuelPlayer* dp, void* pdata, uint32_t len) override;
	void TimeConfirm(DuelPlayer* dp) override;
	void TeamSync(DuelPlayer* dp) override;
	void TeamPromptPref(DuelPlayer* dp, uint8_t show) override;
	void TeamUndo(DuelPlayer* dp, uint8_t kind) override;
	void EndDuel() override;

	void BeforeParsing(const CoreUtils::Packet& packet, int& return_value, bool& record, bool& record_last);
	void Sending(CoreUtils::Packet& packet, int& return_value, bool& record, bool& record_last);
	void AfterParsing(const CoreUtils::Packet& packet, int& return_value, bool& record, bool& record_last);
	void DuelEndProc();
	void WaitforResponse(uint8_t player);
	void RefreshMzone(uint8_t player, uint32_t flag = 0x3981fff);
	void RefreshSzone(uint8_t player, uint32_t flag = 0x3f81fff);
	void RefreshHand(uint8_t player, uint32_t flag = 0x3781fff | QUERY_DUELIST);
	// Team play: send each Deck card's duelist tag (no codes) and refresh both Extra Decks,
	// so clients can draw one pile per duelist
	void RefreshTeamPiles();
	// Team play: a Deck/Extra Deck changed in the current message batch. The refresh waits for the
	// end of the batch: mid-batch the engine is already ahead of what clients have been sent, and
	// a refresh describing more cards than a client's pile holds would overrun it.
	bool team_piles_dirty{ false };
	// Team play: the last prompt sent to a team, re-sent if the engine rejects an answer
	// (MSG_RETRY) instead of ending the duel as a draw like a normal duel does
	CoreUtils::Packet team_last_prompt;
	int8_t team_last_prompt_team{ -1 };
	int team_retries{ 0 };

	// ---- Team play: partner prompts (each player may hide prompts that belong to their teammate)
	std::map<DuelPlayer*, bool> team_show_partner;   // missing = shown (default)
	int8_t team_cur_owner[4]{ -1, -1, -1, -1 };              // teammate who started the current action, per team
	struct TeamLinkOwner { uint8_t team; int8_t duelist; };
	std::map<uint32_t, TeamLinkOwner> team_link_owner; // chain link -> who activated it
	uint32_t team_active_link{ 0 };                  // chain link being activated or resolved (0: none)
	std::set<DuelPlayer*> team_prompt_recipients;    // who may answer the open prompt (empty: the whole team)
	event* team_takeover_timer{ nullptr };
	bool TeamIsRecipient(DuelPlayer* dp) const { return team_prompt_recipients.empty() || team_prompt_recipients.count(dp); }
	uint8_t TeamPromptOwners(uint8_t team, const CoreUtils::Packet& packet) const;
	uint8_t TeamPromptAudience(uint8_t team, const CoreUtils::Packet& packet, uint8_t& named);
	void StartTeamTakeover();
	int8_t TeamCardDuelist(uint8_t team, const uint8_t* loc_info) const;
	void SendTeamPrompt(uint8_t team, const CoreUtils::Packet& packet);
	void TeamTakeover();
	static void TeamTakeoverTimer(evutil_socket_t fd, short events, void* arg);
	void TeamTrack(const CoreUtils::Packet& packet);

	// ---- Team play: undo (rebuild the duel from its recipe and replay every answer but the last action)
	OCG_DuelOptions team_recipe_opts{};
	std::vector<OCG_NewCardInfo> team_recipe_cards;
	std::vector<uint8_t> team_start_buf;             // the MSG_START sent to observers
	size_t team_last_replay_size{ 0 }, team_new_replay_size{ 0 };
	std::vector<std::vector<uint8_t>> team_responses;
	std::vector<uint8_t> team_response_actors; // who started each of those actions, see TeamSetActor
	void TeamSetActor(uint8_t actor);
	uint8_t TeamActionStarter(DuelPlayer* dp, const uint8_t* data, uint32_t len);
	struct TeamUndoPoint { size_t response; int turn; };
	std::vector<TeamUndoPoint> team_undo_points;
	uint8_t team_turn_player{ 0 };
	int8_t team_undo_pending{ -1 };                  // team that asked for an undo
	uint8_t team_undo_actor{ 0xff };                 // the duelist who asked
	uint8_t team_undo_accepted{ 0 };                 // opposing teams that agreed (one bit each)

	// ---- Three and four teams. Teams are counted from 0 in turn order here; the engine's messages and
	// the ones built here for clients name them 8 to 11 ("raw"), as 2 already means "nobody".
	int team_count{ 2 };
	uint8_t team_order[4]{ 0, 1, 2, 3 };             // the lobby team of each team of this duel, in turn order
	uint8_t TeamOfLobby(uint8_t lobby_team) const { return static_cast<uint8_t>(std::find(team_order, team_order + team_count, lobby_team) - team_order); }
	bool team_is_out[4]{};                           // eliminated
	bool team_surrendered[4]{};                      // gave up or all left: taken out at the engine's next check
	uint32_t team_auto_choices{ 0 };                 // made for a team that gave up, until it is taken out
	bool team_auto_cancelled{ false };               // one of them was to cancel
	struct TeamSurrenderPoint { size_t response; uint8_t team; };
	std::vector<TeamSurrenderPoint> team_surrenders; // when they did, to rebuild the duel for an undo
	std::list<DuelPlayer> team_gone;                 // stand-ins for duelists who left; their team plays on
	static constexpr uint8_t DRAW = 4;               // in match_result
	bool IsMulti() const { return team_count > 2; }
	uint8_t RawTeam(uint8_t team) const { return IsMulti() ? static_cast<uint8_t>(8 + team) : team; }
	static uint8_t TeamIndex(uint8_t raw) { return raw >= 8 && raw < 12 ? static_cast<uint8_t>(raw - 8) : raw; }
	uint8_t TeamOfPlayer(const DuelPlayer* dp) const {
		if(IsMulti())
			return static_cast<uint8_t>(dp->type / players.home_size);
		return dp->type < players.home_size ? 0 : 1;
	}
	uint32_t SeatCount() const { return players.home_size + players.opposing_size * (team_count - 1); }
	uint8_t ObserverType() const { return IsMulti() ? NETPLAYER_TYPE_OBSERVER_MULTI : NETPLAYER_TYPE_OBSERVER; }
	// Its prompts are answered by the server: the practice stand-in, or a team that gave up
	bool IsAutoTeam(int8_t team) { return team >= 0 && (team == PracticeTeam() || team_surrendered[team]); }
	void SetTeamOrder(const uint8_t* order);
	void StartMultiDuel();
	void BeginDuel();
	void SurrenderTeam(uint8_t team, uint8_t reason);
	void DuelistLeft(DuelPlayer* dp);
	void RecordSurrender(uint8_t team);
	void CancelUndo();
	// The last packet again: to one team, or to everybody else
	void ResendToTeam(uint8_t team);
	void ResendToOthers(uint8_t team);
	void TeamNewCard(OCG_NewCardInfo info);
	void TeamRebuildTo(size_t responses);
	void TeamResync(uint8_t team, uint8_t actor);
	void TeamUndoNow(uint8_t team, uint8_t actor);
	void TeamSendToAll(void* buffer, size_t len);
	void RefreshGrave(uint8_t player, uint32_t flag = 0x381fff);
	void RefreshExtra(uint8_t player, uint32_t flag = 0x381fff);
	void RefreshLocation(uint8_t player, uint32_t flag, uint8_t location);
	void RefreshSingle(uint8_t player, uint8_t location, uint8_t sequence, uint32_t flag = 0x3f81fff);

	static void GenericTimer(evutil_socket_t fd, short events, void* arg);

	void PseudoRefreshDeck(uint8_t player, uint32_t flag = 0x1181fff);
	static ReplayStream replay_stream;

protected:
	std::vector<CoreUtils::Packet> packets_cache;
	class duelist {
	public:
		DuelPlayer* player;
		bool ready;
		Deck odeck{};
		Deck pdeck{};
		uint32_t deck_error;
		duelist() : player(0), ready(false), deck_error(0) {}
		duelist(DuelPlayer* _player) : player(_player), ready(false), deck_error(0) {}
		void Clear() { player = nullptr; ready = false; pdeck.clear(); odeck.clear(); deck_error = 0; }
		operator bool() const {
			return !!player;
		}
		operator DuelPlayer*() const {
			return player;
		}
		bool operator==(DuelPlayer* rhs) {
			return rhs == player;
		}
		auto operator=(DuelPlayer* rhs) {
			Clear();
			player = rhs;
			return *this;
		}
	};
	bool CheckReady();
	int8_t GetFirstFree(int8_t start = 0);
	void SetAtPos(DuelPlayer* dp, size_t pos);
	duelist& GetAtPos(uint8_t pos);
	void Catchup(DuelPlayer* dp);
	uint8_t GetPos(DuelPlayer* dp);
	void OrderPlayers(std::vector<duelist>& players, size_t offset = 0);
	template<typename T, typename T2>
	inline void Iter(T& list, const T2& func) {
		for(auto& dlr : list) {
			if(dlr)
				func(dlr);
		}
	}

#if (!defined(_LIBCPP_VERSION) || _LIBCPP_VERSION >= 7000) && \
	((defined(_MSVC_LANG) && _MSVC_LANG >= 201703L) || __cplusplus >= 201703L)
	template<typename T, typename... Arg>
	using FunctionResult = std::invoke_result_t<T, Arg...>;
#else
	template<typename T, typename... Arg>
	using FunctionResult = std::result_of_t<T(Arg...)>;
#endif

	template<typename T, typename T2>
	using EnableIf = std::enable_if_t<std::is_same_v<FunctionResult<T, duelist&>, T2>, int>;
	template<typename T, EnableIf<T, void> = 0>
	inline void IteratePlayers(T func) {
		Iter(players.home, func);
		Iter(players.opposing, func);
		for(auto& team : players.further)
			Iter(team, func);
	}
	template<typename T, EnableIf<T, bool> = 0>
	inline bool IteratePlayers(T func) {
		for(auto& dueler : players.home) {
			if(dueler && !func(dueler))
				return false;
		}
		for(auto& dueler : players.opposing) {
			if(dueler && !func(dueler))
				return false;
		}
		for(auto& team : players.further) {
			for(auto& dueler : team) {
				if(dueler && !func(dueler))
					return false;
			}
		}
		return true;
	}
	template<typename T>
	inline void IteratePlayersAndObs(T func) {
		IteratePlayers(func);
		Iter(observers, func);
	}
	inline void ResendToAll();
	inline void ResendToAll(DuelPlayer* except);
	struct {
		std::vector<duelist> home;
		std::vector<duelist> opposing;
		std::vector<duelist> further[2]; // the third and fourth team
		uint32_t home_size, opposing_size;
		std::vector<duelist>::iterator home_iterator, opposing_iterator;
	} players;
	DuelPlayer* cur_player[4]{};
	std::set<DuelPlayer*> observers;
	uint8_t hand_result[2];
	uint8_t last_response;
	Replay last_replay;
	Replay new_replay;
	bool relay;
	// Team play: both duelists of a team receive every prompt; the first answer wins
	bool team_play{ false };
	// Team play: the team with an open prompt, or -1
	int8_t team_prompt_open{ -1 };
	// Team play: duelists told their prompt was taken, until they confirm with CTOS_TEAM_SYNC.
	// Any answer they sent before that confirmation is stale and must be dropped.
	std::map<DuelPlayer*, int> awaiting_team_sync; // how many confirmations each one still owes
	// Team play practice (no opponents): a stand-in with no Deck and no connection fills the empty
	// team, so the duel runs as usual. The server passes its turns (action menus, chain windows) and
	// gives any other choice it would make to the practising team.
	DuelPlayer practice_bot;
	bool practice{ false };
	std::vector<uint8_t> practice_answer;
	event* practice_timer{ nullptr };
	int8_t PracticeTeam();
	void PracticeBotReady();
	void PracticeRespond(uint8_t team, const CoreUtils::Packet& packet);
	bool AnswerForLeavingTeam(const CoreUtils::Packet& packet);
	void SchedulePracticeAnswer();
	static void PracticeTimer(evutil_socket_t fd, short events, void* arg);
	// Send "go first or second?": to the chooser, or in practice to everyone in the practising team
	void SendSelectTP(DuelPlayer* chooser);
	static bool IsIn(std::vector<duelist>& team, DuelPlayer* dp) {
		for(auto& dueler : team)
			if(dueler.player == dp)
				return true;
		return false;
	}
	std::vector<duelist>& TeamOf(uint8_t team) {
		if(team == 0)
			return players.home;
		return team == 1 || !IsMulti() ? players.opposing : players.further[(team - 2) & 1];
	}
	int best_of;
	uint32_t match_kill;
	bool swapped;
	uint32_t turn_count;
	std::vector<uint8_t> match_result;
	uint16_t time_limit[4]{};
	int16_t grace_period;
};

}

#endif //GENERIC_DUEL_H

