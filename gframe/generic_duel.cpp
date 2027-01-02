#include <algorithm>
#include <functional>
#include <limits>
#include <random>
#include <utility>
#include "generic_duel.h"
#include "netserver.h"
#include "game.h"
#include "core_utils.h"

namespace ygo {

ReplayStream GenericDuel::replay_stream;

GenericDuel::GenericDuel(int team1, int team2, bool relay, int best_of, int teams) :
	last_response(2), relay(relay), best_of(best_of), match_kill(0), swapped(false), turn_count(0), grace_period(0) {
	players.home.resize(team1);
	players.opposing.resize(team2);
	players.home_size = team1;
	players.opposing_size = team2;
	seeking_rematch = false;
	if(teams > 2) {
		team_count = std::min(teams, 4);
		players.opposing.resize(team1);
		players.opposing_size = team1;
		for(int i = 2; i < team_count; ++i)
			players.further[i - 2].resize(team1);
	}
}
GenericDuel::~GenericDuel() {
	if(team_takeover_timer)
		event_free(team_takeover_timer);
	if(practice_timer)
		event_free(practice_timer);
}

void GenericDuel::ResendToAll() {
	IteratePlayersAndObs(NetServer::ReSendToPlayer);
}

void GenericDuel::ResendToTeam(uint8_t team) {
	for(auto& dueler : TeamOf(team))
		NetServer::ReSendToPlayer(dueler);
}
void GenericDuel::ResendToOthers(uint8_t team) {
	for(uint8_t i = 0; i < team_count; ++i) {
		if(i != team)
			ResendToTeam(i);
	}
	for(auto& obs : observers)
		NetServer::ReSendToPlayer(obs);
}
void GenericDuel::ResendToAll(DuelPlayer* except) {
	IteratePlayersAndObs([&except](DuelPlayer* dueler) {
		if(except != dueler)
			NetServer::ReSendToPlayer(dueler);
	});
}

void GenericDuel::Chat(DuelPlayer* dp, void* pdata, int len) {
	STOC_Chat2 scc;
	memcpy(scc.client_name, dp->name, 40);
	uint16_t* msg = (uint16_t*)pdata;
	int msglen = BufferIO::CopyStr(msg, scc.msg, std::min(256, len));
	if(dp->type >= SeatCount()) {
		scc.type = STOC_Chat2::PTYPE_OBS;
		NetServer::SendBufferToPlayer(nullptr, STOC_CHAT_2, &scc, 4 + 40 + (msglen * 2));
		ResendToAll();
		return;
	}
	if(IsMulti()) {
		const auto team = TeamOfPlayer(dp);
		scc.type = STOC_Chat2::PTYPE_DUELIST;
		for(const bool same : { true, false }) {
			scc.is_team = same;
			NetServer::SendBufferToPlayer(nullptr, STOC_CHAT_2, &scc, 4 + 40 + (msglen * 2));
			if(same)
				ResendToTeam(team);
			else
				ResendToOthers(team);
		}
		return;
	}
	const auto is_first_team = GetPos(dp) < players.home_size;
	scc.is_team = is_first_team;
	scc.type = STOC_Chat2::PTYPE_DUELIST;
	NetServer::SendBufferToPlayer(nullptr, STOC_CHAT_2, &scc, 4 + 40 + (msglen * 2));
	Iter(players.home, NetServer::ReSendToPlayer);
	scc.is_team = !is_first_team;
	NetServer::SendBufferToPlayer(nullptr, STOC_CHAT_2, &scc, 4 + 40 + (msglen * 2));
	Iter(players.opposing, NetServer::ReSendToPlayer);
	Iter(observers, NetServer::ReSendToPlayer);
}
bool GenericDuel::CheckReady() {
	bool ready1 = true, ready2 = true;
	bool ready_atleast11 = false, ready_atleast12 = false;
	for(int i = 2; i < team_count; ++i) {
		for(auto& dueler : players.further[i - 2]) {
			if(!dueler || !dueler.ready)
				return false;
		}
	}
	for(auto& dueler : players.home) {
		if(dueler) {
			ready1 = dueler.ready && ready1;
			ready_atleast11 = ready_atleast11 || dueler.ready;
		} else {
			ready1 = false;
		}
	}
	for(auto& dueler : players.opposing) {
		if(dueler) {
			ready2 = dueler.ready && ready2;
			ready_atleast12 = ready_atleast12 || dueler.ready;
		} else {
			ready2 = false;
		}
	}
	if(relay && match_result.empty()) {
		return ready_atleast11 && ready_atleast12;
	}
	return ready1 && ready2;
}
int8_t GenericDuel::GetFirstFree(int8_t start) {
	const auto seats = static_cast<int8_t>(SeatCount());
	for(int8_t i = start, j = 0; j < seats; i = (i + 1) % seats, j++) {
		if(!GetAtPos(static_cast<uint8_t>(i)))
			return i;
	}
	return -1;
}
uint8_t GenericDuel::GetPos(DuelPlayer* dp) {
	uint32_t first = 0;
	for(uint8_t team = 0; team < team_count; ++team) {
		auto& members = TeamOf(team);
		for(size_t i = 0; i < members.size(); i++) {
			if(members[i] == dp)
				return static_cast<uint8_t>(first + i);
		}
		first += team == 0 ? players.home_size : players.opposing_size;
	}
	return static_cast<uint8_t>(~uint8_t());
}
void GenericDuel::OrderPlayers(std::vector<duelist>& duelists, size_t offset) {
	for(auto it = duelists.begin(); it != duelists.end();) {
		if(!it->player) {
			it = duelists.erase(it);
			continue;
		}
		it++;
	}
	for(size_t i = 0; i < duelists.size(); i++) {
		if(duelists[i].player->type != (i + offset)) {
			STOC_HS_PlayerChange scpc;
			scpc.status = static_cast<uint8_t>((duelists[i].player->type << 4) | (i + offset));
			NetServer::SendPacketToPlayer(nullptr, STOC_HS_PLAYER_CHANGE, scpc);
			ResendToAll();
			STOC_TypeChange sctc;
			sctc.type = static_cast<uint8_t>((duelists[i] == host_player ? 0x10 : 0) | (i + offset));
			NetServer::SendPacketToPlayer(duelists[i], STOC_TYPE_CHANGE, sctc);
			duelists[i].player->type = static_cast<uint8_t>(i + offset);
		}
	}
}
void GenericDuel::SetAtPos(DuelPlayer* dp, size_t pos) {
	GetAtPos(static_cast<uint8_t>(pos)) = dp;
}
GenericDuel::duelist& GenericDuel::GetAtPos(uint8_t pos) {
	if(pos < players.home_size)
		return players.home[pos];
	const uint32_t rest = pos - players.home_size;
	if(!IsMulti())
		return players.opposing[rest];
	return TeamOf(static_cast<uint8_t>(1 + rest / players.opposing_size))[rest % players.opposing_size];
}
void GenericDuel::Catchup(DuelPlayer* dp) {
	if(!pduel) {
		observers.insert(dp);
		return;
	}
	if(IsMulti()) {
		auto packed = PackTeamOrder(team_order, team_count);
		NetServer::SendBufferToPlayer(dp, STOC_TP_RESULT, &packed, 1);
	}
	char buf = 1;
	NetServer::SendPacketToPlayer(dp, STOC_CATCHUP, buf);
	for(size_t i = 0; i < packets_cache.size(); i++)
		NetServer::SendCoreUtilsPacketToPlayer(dp, STOC_GAME_MSG, packets_cache[i]);
	buf = 0;
	NetServer::SendPacketToPlayer(dp, STOC_CATCHUP, buf);
	observers.insert(dp);
}
void GenericDuel::JoinGame(DuelPlayer* dp, CTOS_JoinGame* pkt, bool is_creator) {
	static constexpr ClientVersion serverversion{ EXPAND_VERSION(CLIENT_VERSION) };
	if(!is_creator) {
		if(dp->game && dp->type != 0xff) {
			JoinError scem{ JoinError::JERR_UNABLE };
			NetServer::SendPacketToPlayer(dp, STOC_ERROR_MSG, scem);
			return;
		}
		if(pkt->version2 != serverversion) {
			VersionError scem{ serverversion };
			NetServer::SendPacketToPlayer(dp, STOC_ERROR_MSG, scem);
			return;
		}
		wchar_t jpass[20];
		BufferIO::DecodeUTF16(pkt->pass, jpass, 20);
		if(wcscmp(jpass, pass)) {
			JoinError scem{ JoinError::JERR_PASSWORD };
			NetServer::SendPacketToPlayer(dp, STOC_ERROR_MSG, scem);
			return;
		}
	}
	dp->game = this;
	if(duel_stage == DUEL_STAGE_FINGER || duel_stage == DUEL_STAGE_FIRSTGO || duel_stage == DUEL_STAGE_DUELING || duel_stage == DUEL_STAGE_SIDING || seeking_rematch) {
		STOC_JoinGame scjg;
		scjg.info = host_info;
		STOC_TypeChange sctc;
		sctc.type = ObserverType();
		NetServer::SendPacketToPlayer(dp, STOC_JOIN_GAME, scjg);
		NetServer::SendPacketToPlayer(dp, STOC_TYPE_CHANGE, sctc);
		dp->type = ObserverType();
		dp->state = CTOS_LEAVE_GAME;
		if(swapped)
			std::swap(players.home, players.opposing);
		IteratePlayers([this,&dp](DuelPlayer* dueler) {
			STOC_HS_PlayerEnter scpe;
			BufferIO::CopyStr(dueler->name, scpe.name, 20);
			scpe.pos = GetPos(dueler);
			if(IsMulti()) // the seat it has in the lobby
				scpe.pos = static_cast<uint8_t>(team_order[scpe.pos / players.home_size] * players.home_size + scpe.pos % players.home_size);
			NetServer::SendPacketToPlayer(dp, STOC_HS_PLAYER_ENTER, scpe);
		});
		if(swapped)
			std::swap(players.home, players.opposing);
		NetServer::SendPacketToPlayer(dp, STOC_DUEL_START);
		if(seeking_rematch || duel_stage == DUEL_STAGE_SIDING) {
			NetServer::SendPacketToPlayer(dp, STOC_WAITING_SIDE);
		}
		Catchup(dp);
		return;
	}
	auto countPlayers = [](const auto& players) {
		return std::count_if(players.begin(), players.end(), [](auto& p) {return p != nullptr; });
	};
	if(!countPlayers(players.home) && !countPlayers(players.opposing) && observers.empty())
		host_player = dp;
	STOC_JoinGame scjg;
	scjg.info = host_info;
	STOC_TypeChange sctc;
	sctc.type = (host_player == dp) ? 0x10 : 0;
	int8_t free_pos = GetFirstFree();
	if(free_pos != -1) {
		STOC_HS_PlayerEnter scpe;
		BufferIO::CopyStr(dp->name, scpe.name, 20);
		scpe.pos = static_cast<uint8_t>(free_pos);
		NetServer::SendPacketToPlayer(nullptr, STOC_HS_PLAYER_ENTER, scpe);
		ResendToAll();
		SetAtPos(dp, scpe.pos);
		dp->type = scpe.pos;
		sctc.type |= scpe.pos;
	} else {
		observers.insert(dp);
		dp->type = ObserverType();
		sctc.type |= ObserverType();
		STOC_HS_WatchChange scwc;
		scwc.watch_count = (uint16_t)observers.size();
		NetServer::SendPacketToPlayer(nullptr, STOC_HS_WATCH_CHANGE, scwc);
		ResendToAll();
	}
	NetServer::SendPacketToPlayer(dp, STOC_JOIN_GAME, scjg);
	NetServer::SendPacketToPlayer(dp, STOC_TYPE_CHANGE, sctc);
	IteratePlayers([this,&dp](duelist& dueler) {
		STOC_HS_PlayerEnter scpe;
		BufferIO::CopyStr(dueler.player->name, scpe.name, 20);
		scpe.pos = GetPos(dueler);
		NetServer::SendPacketToPlayer(dp, STOC_HS_PLAYER_ENTER, scpe);
		if(dueler.ready) {
			STOC_HS_PlayerChange scpc;
			scpc.status = (scpe.pos << 4) | PLAYERCHANGE_READY;
			NetServer::SendPacketToPlayer(dp, STOC_HS_PLAYER_CHANGE, scpc);
		}
	});
	if(observers.size()) {
		STOC_HS_WatchChange scwc;
		scwc.watch_count = (uint16_t)observers.size();
		NetServer::SendPacketToPlayer(dp, STOC_HS_WATCH_CHANGE, scwc);
	}
}
void GenericDuel::LeaveGame(DuelPlayer* dp) {
	auto HostLeft = [this, &dp]()->bool {
		if(dp == host_player) {
			EndDuel();
			if(duel_stage != DUEL_STAGE_BEGIN || seeking_rematch) {
				NetServer::SendPacketToPlayer(nullptr, STOC_DUEL_END);
				ResendToAll();
			}
			event_del(etimer);
			NetServer::StopServer();
			return true;
		}
		return false;
	};
	if(dp->type >= SeatCount()) {
		if(HostLeft())
			return;
		NetServer::DisconnectPlayer(dp);
		if(observers.erase(dp)) {
			STOC_HS_WatchChange scwc;
			scwc.watch_count = (uint16_t)observers.size();
			NetServer::SendPacketToPlayer(nullptr, STOC_HS_WATCH_CHANGE, scwc);
			ResendToAll();
		}
	} else {
		if(IsMulti() && pduel && dp != host_player) {
			DuelistLeft(dp);
			return;
		}
		auto type = dp->type;
		const auto team = TeamOfPlayer(dp);
		NetServer::DisconnectPlayer(dp);
		IteratePlayers([dp](duelist& dueler) {
			if(dueler == dp)
				dueler.player = nullptr;
		});
		if(duel_stage == DUEL_STAGE_BEGIN && !seeking_rematch) {
			if(HostLeft())
				return;
			STOC_HS_PlayerChange scpc;
			GetAtPos(type).Clear();
			scpc.status = (type << 4) | PLAYERCHANGE_LEAVE;
			NetServer::SendPacketToPlayer(nullptr, STOC_HS_PLAYER_CHANGE, scpc);
			ResendToAll();
		} else {
			if(duel_stage == DUEL_STAGE_SIDING) {
				NetServer::SendPacketToPlayer(nullptr, STOC_DUEL_START);
				IteratePlayers([](duelist& dueler) {
					if(!dueler.ready)
						NetServer::ReSendToPlayer(dueler);
				});
			}
			if(duel_stage != DUEL_STAGE_END) {
				if(!seeking_rematch) {
					uint8_t wbuf[3];
					wbuf[0] = MSG_WIN;
					wbuf[1] = IsMulti() ? 2 : 1 - team; // with more teams nobody has won yet
					wbuf[2] = 0x4;
					NetServer::SendBufferToPlayer(nullptr, STOC_GAME_MSG, wbuf, 3);
					ResendToAll();
					replay_stream.emplace_back(wbuf, 2);
					EndDuel();
				}
				NetServer::SendPacketToPlayer(nullptr, STOC_DUEL_END);
				ResendToAll();
				event_del(etimer);
			}
			NetServer::StopServer();
		}
	}
}
void GenericDuel::ToDuelist(DuelPlayer* dp) {
	int pos = GetFirstFree();
	if(pos == -1)
		return;
	if(dp->type == ObserverType()) {
		observers.erase(dp);
		STOC_HS_PlayerEnter scpe;
		BufferIO::CopyStr(dp->name, scpe.name, 20);
		dp->type = pos;
		scpe.pos = dp->type;
		SetAtPos(dp, scpe.pos);
		STOC_HS_WatchChange scwc;
		scwc.watch_count = (uint16_t)observers.size();
		NetServer::SendPacketToPlayer(nullptr, STOC_HS_PLAYER_ENTER, scpe);
		ResendToAll();
		NetServer::SendPacketToPlayer(nullptr, STOC_HS_WATCH_CHANGE, scwc);
		ResendToAll();
		STOC_TypeChange sctc;
		sctc.type = (dp == host_player ? 0x10 : 0) | dp->type;
		NetServer::SendPacketToPlayer(dp, STOC_TYPE_CHANGE, sctc);
	} else {
		if(dp->type >= SeatCount())
			return;
		if(GetAtPos(dp->type).ready)
			return;
		pos = GetFirstFree(dp->type);
		if(pos == -1)
			return;
		if(IsMulti()) {
			STOC_HS_PlayerMove move{ dp->type, static_cast<uint8_t>(pos) };
			NetServer::SendPacketToPlayer(nullptr, STOC_HS_PLAYER_MOVE, move);
		} else {
			STOC_HS_PlayerChange scpc;
			scpc.status = (dp->type << 4) | pos;
			NetServer::SendPacketToPlayer(nullptr, STOC_HS_PLAYER_CHANGE, scpc);
		}
		ResendToAll();
		STOC_TypeChange sctc;
		sctc.type = (dp == host_player ? 0x10 : 0) | pos;
		NetServer::SendPacketToPlayer(dp, STOC_TYPE_CHANGE, sctc);
		SetAtPos(dp, pos);
		GetAtPos(dp->type) = nullptr;
		dp->type = pos;
	}
}
void GenericDuel::ToObserver(DuelPlayer* dp) {
	if(dp->type >= SeatCount())
		return;
	STOC_HS_PlayerChange scpc;
	scpc.status = (dp->type << 4) | PLAYERCHANGE_OBSERVE;
	NetServer::SendPacketToPlayer(nullptr, STOC_HS_PLAYER_CHANGE, scpc);
	ResendToAll();
	GetAtPos(dp->type) = nullptr;
	dp->type = ObserverType();
	observers.insert(dp);
	STOC_TypeChange sctc;
	sctc.type = (dp == host_player ? 0x10 : 0) | dp->type;
	NetServer::SendPacketToPlayer(dp, STOC_TYPE_CHANGE, sctc);
}
void GenericDuel::PlayerReady(DuelPlayer* dp, bool is_ready) {
	if(dp->type >= SeatCount())
		return;
	auto& dueler = GetAtPos(dp->type);
	if(dueler.ready == is_ready)
		return;
	if(is_ready) {
		DeckError deck_error = DeckManager::CheckDeckSize(dueler.pdeck, host_info.sizes);
		if(deck_error.type == DeckError::NONE && !host_info.no_check_deck_content) {
			if(dueler.deck_error) {
				deck_error.type = DeckError::UNKNOWNCARD;
				deck_error.code = dueler.deck_error;
			} else {
				bool rituals_in_extra = host_info.duel_flag_high & (DUEL_EXTRA_DECK_RITUAL >> 32);
				deck_error = DeckManager::CheckDeckContent(dueler.pdeck, gdeckManager->GetLFList(host_info.lflist),
														   static_cast<DuelAllowedCards>(host_info.rule), host_info.forbiddentypes, rituals_in_extra);
			}
		}
		if(deck_error.type != DeckError::NONE) {
			STOC_HS_PlayerChange scpc;
			scpc.status = (dp->type << 4) | PLAYERCHANGE_NOTREADY;
			NetServer::SendPacketToPlayer(dp, STOC_HS_PLAYER_CHANGE, scpc);
			NetServer::SendPacketToPlayer(dp, STOC_ERROR_MSG, deck_error);
			return;
		}
	}
	dueler.ready = is_ready;
	STOC_HS_PlayerChange scpc;
	scpc.status = (dp->type << 4) | (is_ready ? PLAYERCHANGE_READY : PLAYERCHANGE_NOTREADY);
	NetServer::SendPacketToPlayer(nullptr, STOC_HS_PLAYER_CHANGE, scpc);
	ResendToAll();
}
void GenericDuel::PlayerKick(DuelPlayer* dp, uint8_t pos) {
	if(pos >= SeatCount())
		return;
	auto& dueler = GetAtPos(pos);
	if(dp != host_player || dueler == dp || !dueler)
		return;
	LeaveGame(dueler);
}
void GenericDuel::UpdateDeck(DuelPlayer* dp, void* pdata, uint32_t len) {
	if(dp->type >= SeatCount())
		return;
	auto& dueler = GetAtPos(dp->type);
	if(dueler.ready)
		return;
	auto* deckbuf = static_cast<uint8_t*>(pdata);
	uint32_t mainc = BufferIO::Read<uint32_t>(deckbuf);
	uint32_t sidec = BufferIO::Read<uint32_t>(deckbuf);
	// verify data
	if(mainc + sidec > (len - 8) / 4) {
		DeckError scem{ DeckError::INVALIDSIZE };
		NetServer::SendPacketToPlayer(dp, STOC_ERROR_MSG, scem);
		return;
	}
	bool rituals_in_extra = host_info.duel_flag_high & (DUEL_EXTRA_DECK_RITUAL >> 32);
	if(match_result.empty()) {
		dueler.deck_error = DeckManager::LoadDeckFromBuffer(dueler.pdeck, (uint32_t*)deckbuf, mainc, sidec, rituals_in_extra ? RITUAL_LOCATION::EXTRA : RITUAL_LOCATION::MAIN);
		dueler.odeck = dueler.pdeck;
	} else {
		if(DeckManager::LoadSide(dueler.pdeck, (uint32_t*)deckbuf, mainc, sidec, rituals_in_extra)) {
			dueler.ready = true;
			NetServer::SendPacketToPlayer(dp, STOC_DUEL_START);
			if(CheckReady()) {
				if(IsMulti()) {
					StartMultiDuel();
					return;
				}
				DuelPlayer* player =  match_result[match_result.size() - 1] == 0 ? players.opposing.front() : players.home.front();
				IteratePlayers([](DuelPlayer* dueler) {
					dueler->state = 0xff;
				});
				SendSelectTP(player);
				duel_stage = DUEL_STAGE_FIRSTGO;
			}
		} else {
			STOC_ErrorMsg scem{ ERROR_TYPE::SIDEERROR };
			NetServer::SendPacketToPlayer(dp, STOC_ERROR_MSG, scem);
		}
	}
}
void GenericDuel::StartDuel(DuelPlayer* dp) {
	if(dp != host_player)
		return;
	if(!IteratePlayers([](duelist& dueler) { return dueler.ready; }))
		return;
	if(!CheckReady())
		return;
	{
		const uint64_t flags = (((uint64_t)host_info.duel_flag_low) | ((uint64_t)host_info.duel_flag_high) << 32);
		if(!practice && (flags & DUEL_TEAM_PLAY) && !relay && players.opposing_size == 0 && players.opposing.empty()) {
			practice = true;
			practice_bot = DuelPlayer{};
			BufferIO::EncodeUTF16(L"Practice", practice_bot.name, 20);
			practice_bot.game = this;
			practice_bot.type = static_cast<uint8_t>(players.home_size);
			practice_bot.state = 0xff;
			players.opposing.emplace_back(&practice_bot);
			players.opposing.back().ready = true;
			players.opposing_size = 1;
		}
	}
	OrderPlayers(players.home);
	OrderPlayers(players.opposing, players.home_size);
	players.home_iterator = players.home.begin();
	if(relay)
		players.opposing_iterator = players.opposing.begin();
	else
		players.opposing_iterator = players.opposing.end() - 1;
	//NetServer::StopListen();
	//NetServer::StopBroadcast();
	NetServer::SendPacketToPlayer(nullptr, STOC_DUEL_START);
	IteratePlayers(NetServer::ReSendToPlayer);
	for(auto& obs : observers) {
		obs->state = CTOS_LEAVE_GAME;
		NetServer::ReSendToPlayer(obs);
	}
	if(IsMulti()) {
		StartMultiDuel();
		return;
	}
	if(practice) {
		// Practice: no rock-paper-scissors, the team chooses to go first or second
		IteratePlayers([](DuelPlayer* dueler) {
			dueler->state = 0xff;
		});
		SendSelectTP(nullptr);
		duel_stage = DUEL_STAGE_FIRSTGO;
		return;
	}
	NetServer::SendPacketToPlayer(players.home.front(), STOC_SELECT_HAND);
	NetServer::ReSendToPlayer(players.opposing.front());
	hand_result[0] = 0;
	hand_result[1] = 0;
	players.home.front().player->state = CTOS_HAND_RESULT;
	players.opposing.front().player->state = CTOS_HAND_RESULT;
	duel_stage = DUEL_STAGE_FINGER;
}
void GenericDuel::SendSelectTP(DuelPlayer* chooser) {
	if(practice) {
		const auto bot_team = PracticeTeam();
		for(auto& dueler : TeamOf(static_cast<uint8_t>(bot_team == 0 ? 1 : 0))) {
			NetServer::SendPacketToPlayer(dueler, STOC_SELECT_TP);
			dueler.player->state = CTOS_TP_RESULT;
		}
		return;
	}
	NetServer::SendPacketToPlayer(chooser, STOC_SELECT_TP);
	chooser->state = CTOS_TP_RESULT;
}
void GenericDuel::PracticeBotReady() {
	// Practice: the stand-in always accepts a rematch and has no side deck to change
	if(!practice)
		return;
	for(auto* team : { &players.home, &players.opposing })
		for(auto& dueler : *team)
			if(dueler.player == &practice_bot) {
				dueler.ready = true;
				practice_bot.state = 0xff;
			}
}
int8_t GenericDuel::PracticeTeam() {
	if(!practice)
		return -1;
	return IsIn(players.home, &practice_bot) ? 0 : 1;
}
void GenericDuel::HandResult(DuelPlayer* dp, uint8_t res) {
	if(res > 3 || dp->state != CTOS_HAND_RESULT)
		return;
	if(dp->type == 0)
		hand_result[0] = res;
	else
		hand_result[1] = res;
	if(hand_result[0] && hand_result[1]) {
		STOC_HandResult schr;
		schr.res1 = hand_result[0];
		schr.res2 = hand_result[1];
		NetServer::SendPacketToPlayer(nullptr, STOC_HAND_RESULT, schr);
		for (auto& dueler : players.home)
			NetServer::ReSendToPlayer(dueler);
		for(auto& obs : observers)
			NetServer::ReSendToPlayer(obs);
		schr.res1 = hand_result[1];
		schr.res2 = hand_result[0];
		NetServer::SendPacketToPlayer(nullptr, STOC_HAND_RESULT, schr);
		for(auto& dueler : players.opposing)
			NetServer::ReSendToPlayer(dueler);
		if(hand_result[0] == hand_result[1]) {
			NetServer::SendPacketToPlayer(players.home.front(), STOC_SELECT_HAND);
			NetServer::ReSendToPlayer(players.opposing.front());
			hand_result[0] = 0;
			hand_result[1] = 0;
			players.home.front().player->state = CTOS_HAND_RESULT;
			players.opposing.front().player->state = CTOS_HAND_RESULT;
		} else if((hand_result[0] == 1 && hand_result[1] == 2)
				  || (hand_result[0] == 2 && hand_result[1] == 3)
				  || (hand_result[0] == 3 && hand_result[1] == 1)) {
			NetServer::SendPacketToPlayer(players.opposing.front(), STOC_SELECT_TP);
			players.home.front().player->state = 0xff;
			players.opposing.front().player->state = CTOS_TP_RESULT;
			duel_stage = DUEL_STAGE_FIRSTGO;
		} else {
			NetServer::SendPacketToPlayer(players.home.front(), STOC_SELECT_TP);
			players.opposing.front().player->state = 0xff;
			players.home.front().player->state = CTOS_TP_RESULT;
			duel_stage = DUEL_STAGE_FIRSTGO;
		}
	}
}
void GenericDuel::RematchResult(DuelPlayer* dp, uint8_t rematch) {
	if(seeking_rematch) {
		if(dp->type >= SeatCount())
			return;
		if(!rematch) {
			dp->type = ObserverType();
			seeking_rematch = false; // others may refuse at the same moment
			NetServer::SendPacketToPlayer(nullptr, STOC_DUEL_END);
			ResendToAll();
			duel_stage = DUEL_STAGE_END;
			event_del(etimer);
			NetServer::StopServer();
			return;
		}
		dp->state = 0xff;
		auto& dueler = GetAtPos(dp->type);
		dueler.ready = true;
		NetServer::SendPacketToPlayer(dp, STOC_DUEL_START);
		if(CheckReady()) {
			seeking_rematch = false;
			if(IsMulti()) {
				match_result.clear();
				StartMultiDuel();
				return;
			}
			DuelPlayer* player = match_result[match_result.size() - 1] == 0 ? players.opposing.front() : players.home.front();
			match_result.clear();
			IteratePlayers([](DuelPlayer* dueler) {
				dueler->state = 0xff;
			});
			SendSelectTP(player);
			duel_stage = DUEL_STAGE_FIRSTGO;
		}
	}
}
void GenericDuel::TPResult(DuelPlayer* dp, uint8_t tp) {
	if(dp->state != CTOS_TP_RESULT)
		return;
	uint8_t order[4]{};
	if(IsMulti() && !UnpackTeamOrder(tp, order, team_count))
		return;
	IteratePlayers([](DuelPlayer* dueler) {
		dueler->state = 0xff;
	});
	duel_stage = DUEL_STAGE_DUELING;
	if(IsMulti()) {
		SetTeamOrder(order);
		BeginDuel();
		return;
	}
	if(swapped) tp = 1 - tp;
	if((!swapped && ((tp == 1 && IsIn(players.opposing, dp)) || (tp == 0 && IsIn(players.home, dp)))) ||
		(swapped && ((tp == 0 && IsIn(players.opposing, dp)) || (tp == 1 && IsIn(players.home, dp))))) {
		std::swap(players.opposing, players.home);
		std::swap(players.home_size, players.opposing_size);
		for(auto& val : match_result) {
			if(val < 2)
				val = 1 - val;
		}
		for(uint8_t i = 0; i < (uint8_t)players.home.size(); i++)
			players.home[i].player->type = i;
		for(uint8_t i = 0; i < (uint8_t)players.opposing.size(); i++)
			players.opposing[i].player->type = i + players.home_size;
		swapped = !swapped;
	}
	dp->state = CTOS_RESPONSE;
	BeginDuel();
}
// Three or four teams: every team rolls a die, and the highest one picks the whole turn order, which is
// also how the teams sit around the board, clockwise. Teams that share the highest roll, and only those, roll again.
void GenericDuel::StartMultiDuel() {
	IteratePlayers([](DuelPlayer* dueler) {
		dueler->state = 0xff;
	});
	auto rnd = Utils::GetRandomNumberGenerator();
	constexpr size_t MAX_ROUNDS = 100;
	std::vector<uint8_t> packet{ static_cast<uint8_t>(team_count), 0 };
	std::vector<uint8_t> rolling;
	for(uint8_t team = 0; team < team_count; ++team)
		rolling.push_back(team);
	while(rolling.size() > 1 && packet[1] < MAX_ROUNDS) {
		std::vector<uint8_t> rolls(team_count);
		for(const auto team : rolling)
			rolls[team] = static_cast<uint8_t>(std::uniform_int_distribution<>(1, 6)(rnd));
		const auto highest = *std::max_element(rolls.begin(), rolls.end());
		rolling.clear();
		for(uint8_t team = 0; team < team_count; ++team) {
			if(rolls[team] == highest)
				rolling.push_back(team);
		}
		packet.insert(packet.end(), rolls.begin(), rolls.end());
		++packet[1];
	}
	const auto winner = rolling.front();
	packet.push_back(winner);
	NetServer::SendBufferToPlayer(nullptr, STOC_TEAM_DICE, packet.data(), packet.size());
	ResendToAll();
	duel_stage = DUEL_STAGE_FIRSTGO;
	// Any of its duelists may pick; the first answer counts
	for(auto& dueler : TeamOf(TeamOfLobby(winner))) {
		NetServer::SendPacketToPlayer(dueler, STOC_SELECT_TP);
		dueler.player->state = CTOS_TP_RESULT;
	}
}
void GenericDuel::SetTeamOrder(const uint8_t* order) {
	std::vector<std::vector<duelist>> teams;
	uint8_t moved_to[4]{};
	for(uint8_t i = 0; i < team_count; ++i)
		teams.push_back(std::move(TeamOf(i)));
	for(uint8_t i = 0; i < team_count; ++i) {
		const auto from = TeamOfLobby(order[i]);
		TeamOf(i) = std::move(teams[from]);
		moved_to[from] = i;
	}
	for(auto& val : match_result) {
		if(val < team_count)
			val = moved_to[val];
	}
	std::copy_n(order, team_count, team_order);
	IteratePlayers([this](DuelPlayer* dueler) {
		dueler->type = GetPos(dueler);
	});
	// Everybody, observers too, hears of it before the duel starts
	auto packed = PackTeamOrder(team_order, team_count);
	NetServer::SendBufferToPlayer(nullptr, STOC_TP_RESULT, &packed, 1);
	ResendToAll();
}
void GenericDuel::BeginDuel() {
	players.home_iterator = players.home.begin();
	if(relay)
		players.opposing_iterator = players.opposing.begin();
	else
		players.opposing_iterator = players.opposing.end() - 1;
	turn_count = 0;
	cur_player[0] = players.home_iterator->player;
	cur_player[1] = players.opposing_iterator->player;
	for(int i = 2; i < team_count; ++i)
		cur_player[i] = players.further[i - 2].front().player;
	const auto seed = Utils::GetRandomNumberGeneratorSeed();
	auto replay_header = ExtendedReplayHeader::CreateDefaultHeader(REPLAY_YRP1, static_cast<uint32_t>(time(nullptr)));
	replay_header.SetSeed(seed);
	if(IsMulti())
		replay_header.base.flag |= REPLAY_MULTI_TEAM;
	last_replay.BeginRecord(true, EPRO_TEXT("./replay/_LastReplay.yrp"));
	last_replay.WriteHeader(replay_header);
	//records the replay with the new system
	new_replay.BeginRecord();
	replay_header.base.id = REPLAY_YRPX;
	new_replay.WriteHeader(replay_header);
	last_replay.Write<uint32_t>(static_cast<uint32_t>(players.home.size()), false);
	new_replay.Write<uint32_t>(static_cast<uint32_t>(players.home.size()), false);
	for(auto& dueler : players.home) {
		last_replay.WriteData(dueler.player->name, 40, false);
		new_replay.WriteData(dueler.player->name, 40, false);
	}
	last_replay.Write<uint32_t>(static_cast<uint32_t>(players.opposing.size()), false);
	new_replay.Write<uint32_t>(static_cast<uint32_t>(players.opposing.size()), false);
	for(auto& dueler : players.opposing) {
		last_replay.WriteData(dueler.player->name, 40, false);
		new_replay.WriteData(dueler.player->name, 40, false);
	}
	if(IsMulti()) {
		for(auto* replay : { &last_replay, &new_replay }) {
			replay->Write<uint32_t>(team_count - 2, false);
			for(uint8_t i = 2; i < team_count; ++i) {
				replay->Write<uint32_t>(static_cast<uint32_t>(TeamOf(i).size()), false);
				for(auto& dueler : TeamOf(i))
					replay->WriteData(dueler.player->name, 40, false);
			}
		}
	}
	replay_stream.clear();
	std::fill(std::begin(time_limit), std::end(time_limit), static_cast<uint16_t>(host_info.time_limit ? (host_info.time_limit + 5) : 0));
	uint64_t opt = (((uint64_t)host_info.duel_flag_low) | ((uint64_t)host_info.duel_flag_high) << 32);
	// Team play needs 1 to 3 duelists per team and no relay
	team_play = (opt & DUEL_TEAM_PLAY) && !relay && !players.home.empty() && players.home.size() <= 3
		&& !players.opposing.empty() && players.opposing.size() <= 3;
	if(!team_play)
		opt &= ~((uint64_t)DUEL_TEAM_PLAY);
	team_prompt_open = -1;
	awaiting_team_sync.clear();
	team_piles_dirty = false;
	team_last_prompt_team = -1;
	team_retries = 0;
	std::fill(std::begin(team_cur_owner), std::end(team_cur_owner), static_cast<int8_t>(-1));
	team_link_owner.clear();
	team_active_link = 0;
	team_prompt_recipients.clear();
	team_turn_player = 0;
	std::fill(std::begin(team_is_out), std::end(team_is_out), false);
	std::fill(std::begin(team_surrendered), std::end(team_surrendered), false);
	team_auto_choices = 0;
	team_auto_cancelled = false;
	team_surrenders.clear();
	if(host_info.no_shuffle_deck)
		opt |= ((uint64_t)DUEL_PSEUDO_SHUFFLE);
	OCG_Player team = { host_info.start_lp, host_info.start_hand, host_info.draw_count };
	team_recipe_opts = { { seed[0], seed[1], seed[2], seed[3] }, opt, team, team };
	team_recipe_cards.clear();
	pduel = mainGame->SetupDuel(team_recipe_opts, static_cast<uint8_t>(team_count));
	if(!host_info.no_shuffle_deck) {
		auto rnd = Utils::GetRandomNumberGenerator();
		IteratePlayers([&rnd](duelist& dueler) {
			std::shuffle(dueler.pdeck.main.begin(), dueler.pdeck.main.end(), rnd);
		});
	}
	new_replay.Write<uint64_t>(opt);
	last_replay.Write<uint32_t>(host_info.start_lp, false);
	last_replay.Write<uint32_t>(host_info.start_hand, false);
	last_replay.Write<uint32_t>(host_info.draw_count, false);
	last_replay.Write<uint64_t>(opt, false);
	last_replay.Flush();
	//
	std::vector<uint32_t> extracards;
	if(host_info.extra_rules & SEALED_DUEL)
		extracards.push_back(511005092);
	if(host_info.extra_rules & BOOSTER_DUEL)
		extracards.push_back(511005093);
	if(host_info.extra_rules & CONCENTRATION_DUEL)
		extracards.push_back(511004322);
	if(host_info.extra_rules & BOSS_DUEL)
		extracards.push_back(95000000);
	if(host_info.extra_rules & BATTLE_CITY)
		extracards.push_back(511004014);
	if(host_info.extra_rules & DUELIST_KINGDOM)
		extracards.push_back(511002621);
	if(host_info.extra_rules & DIMENSION_DUEL)
		extracards.push_back(511600002);
	if(host_info.extra_rules & TURBO_DUEL)
		extracards.push_back(110000000);
	if(host_info.extra_rules & RULE_OF_THE_DAY)
		extracards.push_back(777777777);
	if(host_info.extra_rules & COMMAND_DUEL)
		extracards.push_back(95200000);
	if(host_info.extra_rules & DECK_MASTER)
		extracards.push_back(153999999);
	if(host_info.extra_rules & DESTINY_DRAW)
		extracards.push_back(511004000);
	if(host_info.extra_rules & ACTION_DUEL)
		extracards.push_back(151999999);
	OCG_NewCardInfo card_info = { 0, 0, 0, 0, 0, 0, POS_FACEDOWN_DEFENSE };
	for(auto it = extracards.crbegin(), end = extracards.crend(); it != end; ++it) {
		card_info.code = *it;
		TeamNewCard(card_info);
	}
	for(size_t j = 0; j < players.home.size(); j++) {
		auto& dueler = players.home[j];
		card_info.duelist = static_cast<uint8_t>(j);
		card_info.loc = LOCATION_DECK;
		last_replay.Write<uint32_t>(static_cast<uint32_t>(dueler.pdeck.main.size()), false);
		for(int32_t i = (int32_t)dueler.pdeck.main.size() - 1; i >= 0; --i) {
			card_info.code = dueler.pdeck.main[i]->code;
			TeamNewCard(card_info);
			last_replay.Write<uint32_t>(dueler.pdeck.main[i]->code, false);
		}
		card_info.loc = LOCATION_EXTRA;
		last_replay.Write<uint32_t>(static_cast<uint32_t>(dueler.pdeck.extra.size()), false);
		for(int32_t i = (int32_t)dueler.pdeck.extra.size() - 1; i >= 0; --i) {
			card_info.code = dueler.pdeck.extra[i]->code;
			TeamNewCard(card_info);
			last_replay.Write<uint32_t>(dueler.pdeck.extra[i]->code, false);
		}
	}
	card_info.team = 1;
	card_info.con = 1;
	auto idxinc = [relay=relay, team_play=team_play, size= static_cast<int>(players.opposing.size())](int i)->int {
		if(relay || team_play)
			return i;
		return (i + size - 1) % size;
	};
	for(int32_t j = 0; j < (int32_t)players.opposing.size(); j++) {
		auto& dueler = players.opposing[idxinc(j)];
		card_info.duelist = j;
		card_info.loc = LOCATION_DECK;
		last_replay.Write<uint32_t>(static_cast<uint32_t>(dueler.pdeck.main.size()), false);
		for(int32_t i = (int32_t)dueler.pdeck.main.size() - 1; i >= 0; --i) {
			card_info.code = dueler.pdeck.main[i]->code;
			TeamNewCard(card_info);
			last_replay.Write<uint32_t>(dueler.pdeck.main[i]->code, false);
		}
		card_info.loc = LOCATION_EXTRA;
		last_replay.Write<uint32_t>(static_cast<uint32_t>(dueler.pdeck.extra.size()), false);
		for(int32_t i = (int32_t)dueler.pdeck.extra.size() - 1; i >= 0; --i) {
			card_info.code = dueler.pdeck.extra[i]->code;
			TeamNewCard(card_info);
			last_replay.Write<uint32_t>(dueler.pdeck.extra[i]->code, false);
		}
	}
	for(uint8_t t = 2; t < team_count; ++t) {
		card_info.team = card_info.con = t;
		for(size_t j = 0; j < TeamOf(t).size(); ++j) {
			auto& deck = TeamOf(t)[j].pdeck;
			card_info.duelist = static_cast<uint8_t>(j);
			for(auto* pile : { &deck.main, &deck.extra }) {
				card_info.loc = pile == &deck.main ? LOCATION_DECK : LOCATION_EXTRA;
				last_replay.Write<uint32_t>(static_cast<uint32_t>(pile->size()), false);
				for(auto it = pile->rbegin(); it != pile->rend(); ++it) {
					card_info.code = (*it)->code;
					TeamNewCard(card_info);
					last_replay.Write<uint32_t>((*it)->code, false);
				}
			}
		}
	}
	last_replay.Write<uint32_t>(static_cast<uint32_t>(extracards.size()), false);
	for (auto it = extracards.crbegin(), end = extracards.crend(); it != end; ++it) {
		last_replay.Write<uint32_t>(*it, false);
	}
	last_replay.Flush();
	// MSG_START: who you are (your team; 0x10 for observers, who see the duel from the first lobby team's
	// side), LP of two teams, Deck and Extra Deck sizes of two teams. With more teams (0x20 set) follow
	// the number of teams and the pile sizes of the others.
	uint8_t startbuf[32]{};
	auto* pbuf = startbuf;
	const uint8_t multi_flag = IsMulti() ? 0x20 : 0;
	BufferIO::Write<uint8_t>(pbuf, MSG_START);
	BufferIO::Write<uint8_t>(pbuf, 0);
	BufferIO::Write<uint32_t>(pbuf, host_info.start_lp);
	BufferIO::Write<uint32_t>(pbuf, host_info.start_lp);
	for(uint8_t i = 0; i < team_count; ++i) {
		if(i == 2)
			BufferIO::Write<uint8_t>(pbuf, static_cast<uint8_t>(team_count));
		BufferIO::Write<uint16_t>(pbuf, pduel->DuelQueryCount(i, LOCATION_DECK));
		BufferIO::Write<uint16_t>(pbuf, pduel->DuelQueryCount(i, LOCATION_EXTRA));
	}
	const size_t start_size = pbuf - startbuf;
	for(uint8_t i = 0; i < team_count; ++i) {
		startbuf[1] = multi_flag | i;
		NetServer::SendBufferToPlayer(nullptr, STOC_GAME_MSG, startbuf, start_size);
		ResendToTeam(i);
	}
	const uint8_t first_lobby_team = IsMulti() ? TeamOfLobby(0) : swapped ? 1 : 0;
	startbuf[1] = 0x10 | multi_flag | first_lobby_team;
	NetServer::SendBufferToPlayer(nullptr, STOC_GAME_MSG, startbuf, start_size);
	for(auto& obs : observers)
		NetServer::ReSendToPlayer(obs);
	packets_cache.emplace_back(startbuf, start_size);
	team_start_buf.assign(startbuf, startbuf + start_size);
	startbuf[1] = multi_flag;
	replay_stream.emplace_back(startbuf, start_size - 1);
	if(team_play) {
		// Tell each client which duelist of its team it is (its index matches the index its deck was
		// loaded with) and every duelist's name, for the duelist-choice prompts.
		// Layout: MSG_TEAM_INFO, my duelist index, 3 x name[20] per core team, the lobby team that is core
		// team 0 (with two teams: 1 if they are swapped), then the number of duelists of each core team
		constexpr size_t NAME = 20 * sizeof(uint16_t);
		const size_t names = 3 * team_count * NAME;
		std::vector<uint8_t> info(2 + names + 1 + team_count);
		info[0] = MSG_TEAM_INFO;
		const uint8_t two_teams[]{ static_cast<uint8_t>(swapped ? 1 : 0), static_cast<uint8_t>(swapped ? 0 : 1) };
		info[2 + names] = IsMulti() ? PackTeamOrder(team_order, team_count) : PackTeamOrder(two_teams, 2);
		for(uint8_t team = 0; team < team_count; ++team) {
			auto& members = TeamOf(team);
			const bool empty_team = PracticeTeam() == team;
			info[2 + names + 1 + team] = empty_team ? 0 : static_cast<uint8_t>(members.size());
			for(size_t j = 0; j < members.size() && j < 3 && !empty_team; ++j)
				std::memcpy(&info[2 + (team * 3 + j) * NAME], members[j].player->name, NAME);
		}
		for(uint8_t team = 0; team < team_count; ++team) {
			auto& members = TeamOf(team);
			for(size_t j = 0; j < members.size(); ++j) {
				info[1] = static_cast<uint8_t>(j);
				NetServer::SendBufferToPlayer(members[j].player, STOC_GAME_MSG, info);
			}
		}
		info[1] = 0xff;
		for(auto& obs : observers)
			NetServer::SendBufferToPlayer(obs, STOC_GAME_MSG, info);
	}
	for(uint8_t t = 0; t < team_count; ++t)
		PseudoRefreshDeck(t);
	for(uint8_t t = 0; t < team_count; ++t)
		RefreshExtra(t);
	new_replay.WriteStream(replay_stream);
	// Team play undo: the recordings up to here are the duel's fixed start
	team_last_replay_size = last_replay.RecordedSize();
	team_new_replay_size = new_replay.RecordedSize();
	team_responses.clear();
	team_response_actors.clear();
	team_undo_points.clear();
	team_undo_pending = -1;
	pduel->StartDuel();
	Process();
}
void GenericDuel::Process() {
	std::vector<uint8_t> duelBuffer;
	uint32_t engFlag = 0;
	int stop = 0;
	do {
		engFlag = pduel->DuelProcess();
		for(auto& message : CoreUtils::ParseMessages(pduel.get())) {
			stop = Analyze(std::move(message));
			if(stop)
				break;
		}
		// Team play: clients now have every message of this batch, so their piles match the engine
		if(team_piles_dirty && stop != 2) {
			team_piles_dirty = false;
			RefreshTeamPiles();
		}
	} while(!stop);
	if(engFlag == OCG_DUEL_STATUS_END || stop == 2)
		DuelEndProc();
}
void GenericDuel::DuelEndProc() {
	EndDuel();
	packets_cache.clear();
	int winc[5] = {};
	for(size_t i = 0; i < match_result.size(); ++i)
		winc[match_result[i]]++;
	if(!team_gone.empty()) {
		// Somebody left while the others played on: this room is over
		NetServer::SendPacketToPlayer(nullptr, STOC_DUEL_END);
		ResendToAll();
		duel_stage = DUEL_STAGE_END;
		event_del(etimer);
		// A moment later, so that the result still reaches everybody
		const timeval soon{ 0, 500000 };
		event_base_once(NetServer::GetEventBase(), -1, EV_TIMEOUT, [](evutil_socket_t, short, void*) { NetServer::StopServer(); }, nullptr, &soon);
		return;
	}
	int minvictories = (int)std::ceil(best_of / 2.0);
	if(match_kill || *std::max_element(winc, winc + team_count) >= minvictories || (int)match_result.size() >= best_of) {
		seeking_rematch = true;
		NetServer::SendPacketToPlayer(nullptr, STOC_WAITING_REMATCH);
		ResendToAll();
		NetServer::SendPacketToPlayer(nullptr, STOC_REMATCH);
		IteratePlayers([](duelist& dueler) {
			dueler.pdeck = dueler.odeck;
			dueler.player->state = CTOS_REMATCH_RESPONSE;
			dueler.ready = false;
			NetServer::ReSendToPlayer(dueler);
		});
		duel_stage = DUEL_STAGE_BEGIN;
		PracticeBotReady();
	} else {
		NetServer::SendPacketToPlayer(nullptr, STOC_CHANGE_SIDE);
		IteratePlayers([](duelist& dueler) {
			dueler.ready = false;
			dueler.player->state = CTOS_UPDATE_DECK;
			NetServer::ReSendToPlayer(dueler);
		});
		PracticeBotReady();
		NetServer::SendPacketToPlayer(nullptr, STOC_WAITING_SIDE);
		for(auto& obs : observers)
			NetServer::ReSendToPlayer(obs);
		duel_stage = DUEL_STAGE_SIDING;
	}
}
void GenericDuel::Surrender(DuelPlayer* dp) {
	/*if((players.home.size() + players.opposing.size()) != 2 || (players.home.front() != dp && players.opposing.front() != dp) || !pduel)
		return;*/
	if(IsMulti()) {
		if(pduel && dp->type < SeatCount())
			SurrenderTeam(TeamOfPlayer(dp), 0);
		return;
	}
	if(pduel) {
		uint8_t wbuf[3];
		uint32_t player = dp->type < players.home_size ? 0 : 1;
		wbuf[0] = MSG_WIN;
		wbuf[1] = 1 - player;
		wbuf[2] = 0;
		NetServer::SendBufferToPlayer(nullptr, STOC_GAME_MSG, wbuf, 3);
		ResendToAll();
		replay_stream.emplace_back(wbuf, 2);
		match_result.push_back(1 - player);
		DuelEndProc();
		event_del(etimer);
	}
}
// Three or four teams: a team gives up, runs out of time or has left. The server passes for it until the
// engine takes it out; the others play on, unless only one of them is left.
void GenericDuel::SurrenderTeam(uint8_t team, uint8_t reason) {
	if(!pduel || team >= team_count || team_surrendered[team] || team_is_out[team])
		return;
	team_surrendered[team] = true;
	team_auto_choices = 0;
	team_auto_cancelled = false;
	int remaining = 0;
	uint8_t winner = 0;
	for(uint8_t i = 0; i < team_count; ++i) {
		if(!team_surrendered[i] && !team_is_out[i]) {
			++remaining;
			winner = i;
		}
	}
	if(remaining <= 1) {
		uint8_t wbuf[3] = { MSG_WIN, RawTeam(winner), reason };
		NetServer::SendBufferToPlayer(nullptr, STOC_GAME_MSG, wbuf, 3);
		ResendToAll();
		replay_stream.emplace_back(wbuf, 2);
		match_result.push_back(winner);
		DuelEndProc();
		return;
	}
	RecordSurrender(team);
	team_surrenders.push_back({ team_responses.size(), team });
	const bool asked = team_prompt_open == team;
	CancelUndo();
	if(!asked)
		return;
	// Its open prompt is answered by the server from here on
	if(team_takeover_timer)
		event_del(team_takeover_timer);
	static constexpr uint8_t taken = MSG_TEAM_PROMPT_TAKEN;
	for(auto& dueler : TeamOf(team)) {
		dueler.player->state = 0xff;
		NetServer::SendPacketToPlayer(dueler.player, STOC_GAME_MSG, taken);
	}
	SendTeamPrompt(team, team_last_prompt);
}
void GenericDuel::RecordSurrender(uint8_t team) {
	last_replay.Write<uint8_t>(0, false);
	last_replay.Write<uint8_t>(0xc0 | team, false);
	pduel->DuelSurrenderTeam(team);
}
// Someone left a duel of three or four teams: teammates still there play on with that duelist's cards
void GenericDuel::DuelistLeft(DuelPlayer* dp) {
	const auto team = TeamOfPlayer(dp);
	team_gone.push_back(*dp);
	auto* stand_in = &team_gone.back();
	stand_in->bev = nullptr;
	stand_in->state = 0xff;
	auto& members = TeamOf(team);
	bool anyone = false;
	for(auto& dueler : members) {
		if(dueler.player == dp)
			dueler.player = stand_in; // keeps the Deck
		anyone = anyone || dueler.player->bev;
	}
	if(cur_player[team] == dp)
		cur_player[team] = stand_in;
	awaiting_team_sync.erase(dp);
	team_show_partner.erase(dp);
	const bool was_asked = team_prompt_recipients.erase(dp) != 0;
	NetServer::DisconnectPlayer(dp);
	if(!anyone) {
		SurrenderTeam(team, 4);
		return;
	}
	// The open prompt was only this duelist's: their teammates get it
	if(was_asked && team_prompt_recipients.empty() && team_prompt_open == team) {
		team_prompt_recipients.insert(stand_in);
		if(team_undo_pending < 0)
			TeamTakeover();
	}
}
#define SEND(to) NetServer::SendCoreUtilsPacketToPlayer(to, STOC_GAME_MSG, packet)
// Prompts and private info: to the active duelist, or in team play to both duelists of the team
#define SEND_TEAM(team) do { 	if(team_play) { 		SEND(nullptr); 		for(auto& team_dueler : TeamOf(TeamIndex(team))) 			NetServer::ReSendToPlayer(team_dueler); 	} else { 		SEND(cur_player[TeamIndex(team)]); 	} } while(0)
void GenericDuel::BeforeParsing(const CoreUtils::Packet& packet, [[maybe_unused]] int& return_value, [[maybe_unused]] bool& record, bool& record_last) {
	const auto* pbuf = packet.data();
	switch(packet.message) {
	case MSG_SELECT_BATTLECMD:
	case MSG_SELECT_IDLECMD: {
		for(uint8_t t = 0; t < team_count; ++t)
			RefreshMzone(t);
		for(uint8_t t = 0; t < team_count; ++t)
			RefreshSzone(t);
		for(uint8_t t = 0; t < team_count; ++t)
			RefreshHand(t);
		RefreshTeamPiles();
		record_last = true;
		break;
	}
	case MSG_SELECT_CHAIN:
	case MSG_NEW_TURN: {
		for(uint8_t t = 0; t < team_count; ++t)
			RefreshMzone(t);
		for(uint8_t t = 0; t < team_count; ++t)
			RefreshSzone(t);
		record_last = true;
		break;
	}
	case MSG_FLIPSUMMONING: {
		pbuf += 4;
		CoreUtils::loc_info info = CoreUtils::ReadLocInfo(pbuf, false);
		RefreshSingle(info.controler, info.location, info.sequence);
		record_last = true;
		break;
	}
	default:
		return;
	}
}
void GenericDuel::Sending(CoreUtils::Packet& packet, int& return_value, bool& record, [[maybe_unused]] bool& record_last) {
	uint8_t& message = packet.message;
	uint32_t type, count;
	uint8_t player; // as the engine names it, see TeamIndex
	uint8_t* pbufw;
	auto* pbuf = packet.data();
	switch (message) {
	case MSG_RETRY: {
		// Team play: with two people answering, a stale click can reach the engine. Ask the team
		// again (the engine keeps the prompt open) rather than ending the duel; give up after 5.
		if(team_play && team_last_prompt_team >= 0 && team_retries < 5) {
			++team_retries;
			record = false;
			const uint8_t team = static_cast<uint8_t>(team_last_prompt_team);
			SendTeamPrompt(team, team_last_prompt);
			return_value = 1;
			break;
		}
		SEND(nullptr);
		ResendToAll();
		match_result.push_back(DRAW);
		return_value = 2;
		break;
	}
	case MSG_HINT: {
		type = BufferIO::Read<uint8_t>(pbuf);
		player = BufferIO::Read<uint8_t>(pbuf);
		switch (type) {
		case 1:
		case 2:
		case 3:
		case 5: {
			SEND_TEAM(player);
			record = false;
			break;
		}
		case 4:
		case 6:
		case 7:
		case 8:
		case 9:
		case 11: {
			SEND(nullptr);
			ResendToAll(cur_player[TeamIndex(player)]);
			break;
		}
		case 10:
		case 201:
		case 202:
		case 203: {
			SEND(nullptr);
			ResendToAll();
			break;
		}
		case 200: {
			SEND(nullptr);
			ResendToTeam(TeamIndex(player));
		}
		}
		break;
	}
	case MSG_SELECT_BATTLECMD:
	case MSG_SELECT_IDLECMD: {
		player = BufferIO::Read<uint8_t>(pbuf);
		if(team_play)
			SendTeamPrompt(TeamIndex(player), packet);
		else {
			WaitforResponse(player);
			SEND_TEAM(player);
		}
		record = false;
		return_value = 1;
		break;
	}
	case MSG_WIN: {
		player = BufferIO::Read<uint8_t>(pbuf);
		type = BufferIO::Read<uint8_t>(pbuf);
		SEND(nullptr);
		ResendToAll();
		if(IsMulti())
			player = player >= 8 ? TeamIndex(player) : DRAW;
		if(player >= team_count)
			match_result.push_back(DRAW);
		else
			match_result.push_back(player);
		return_value = 2;
		break;
	}
	case MSG_SELECT_EFFECTYN:
	case MSG_SELECT_YESNO:
	case MSG_SELECT_OPTION:
	case MSG_SELECT_CHAIN:
	case MSG_SELECT_PLACE:
	case MSG_SELECT_DISFIELD:
	case MSG_SELECT_POSITION:
	case MSG_SELECT_COUNTER:
	case MSG_SELECT_SUM:
	case MSG_SORT_CARD:
	case MSG_SORT_CHAIN:
	case MSG_ROCK_PAPER_SCISSORS:
	case MSG_ANNOUNCE_RACE:
	case MSG_ANNOUNCE_ATTRIB:
	case MSG_ANNOUNCE_CARD:
	case MSG_ANNOUNCE_NUMBER: {
		player = BufferIO::Read<uint8_t>(pbuf);
		if(team_play)
			SendTeamPrompt(TeamIndex(player), packet);
		else {
			WaitforResponse(player);
			SEND_TEAM(player);
		}
		record = false;
		return_value = 1;
		break;
	}
	case MSG_SELECT_CARD: {
		player = BufferIO::Read<uint8_t>(pbuf);
		pbuf += 9;
		count = BufferIO::Read<uint32_t>(pbuf);
		for(uint32_t i = 0; i < count; ++i) {
			pbufw = pbuf;
			/*code = */BufferIO::Read<uint32_t>(pbuf);
			CoreUtils::loc_info info = CoreUtils::ReadLocInfo(pbuf, false);
			if(info.controler != player)
				BufferIO::Write<uint32_t>(pbufw, 0);
		}
		if(team_play)
			SendTeamPrompt(TeamIndex(player), packet);
		else {
			WaitforResponse(player);
			SEND_TEAM(player);
		}
		record = false;
		return_value = 1;
		break;
	}
	case MSG_SELECT_TRIBUTE: {
		player = BufferIO::Read<uint8_t>(pbuf);
		pbuf += 9;
		count = BufferIO::Read<uint32_t>(pbuf);
		for(uint32_t i = 0; i < count; ++i) {
			pbufw = pbuf;
			/*code = */BufferIO::Read<uint32_t>(pbuf);
			int controler = BufferIO::Read<uint8_t>(pbuf);
			pbuf += 6;
			if(controler != player)
				BufferIO::Write<uint32_t>(pbufw, 0);
		}
		if(team_play)
			SendTeamPrompt(TeamIndex(player), packet);
		else {
			WaitforResponse(player);
			SEND_TEAM(player);
		}
		record = false;
		return_value = 1;
		break;
	}
	case MSG_SELECT_UNSELECT_CARD: {
		player = BufferIO::Read<uint8_t>(pbuf);
		pbuf += 10;
		count = BufferIO::Read<uint32_t>(pbuf);
		for(uint32_t i = 0; i < count; ++i) {
			pbufw = pbuf;
			/*code = */BufferIO::Read<uint32_t>(pbuf);
			CoreUtils::loc_info info = CoreUtils::ReadLocInfo(pbuf, false);
			if(info.controler != player)
				BufferIO::Write<uint32_t>(pbufw, 0);
		}
		count = BufferIO::Read<uint32_t>(pbuf);
		for(uint32_t i = 0; i < count; ++i) {
			pbufw = pbuf;
			/*code = */BufferIO::Read<uint32_t>(pbuf);
			CoreUtils::loc_info info = CoreUtils::ReadLocInfo(pbuf, false);
			if(info.controler != player)
				BufferIO::Write<uint32_t>(pbufw, 0);
		}
		if(team_play)
			SendTeamPrompt(TeamIndex(player), packet);
		else {
			WaitforResponse(player);
			SEND_TEAM(player);
		}
		record = false;
		return_value = 1;
		break;
	}
	case MSG_CONFIRM_CARDS: {
		player = BufferIO::Read<uint8_t>(pbuf);
		uint32_t total_cards = BufferIO::Read<uint32_t>(pbuf);
		if(total_cards > 0) {
			/*uint32_t code = */BufferIO::Read<uint32_t>(pbuf);
			/*uint32_t controler = */BufferIO::Read<uint8_t>(pbuf);
			uint8_t location = BufferIO::Read<uint8_t>(pbuf);
			if(location != LOCATION_DECK && location != LOCATION_EXTRA) {
				SEND(nullptr);
				ResendToAll();
				packets_cache.push_back(packet);
			} else {
				SEND_TEAM(player);
			}
		} else {
			SEND(nullptr);
			ResendToAll();
			packets_cache.push_back(packet);
		}
		break;
	}
	case MSG_SHUFFLE_HAND:
	case MSG_SHUFFLE_EXTRA: {
		player = BufferIO::Read<uint8_t>(pbuf);
		count = BufferIO::Read<uint32_t>(pbuf);
		SEND(nullptr);
		ResendToTeam(TeamIndex(player));
		for(uint32_t i = 0; i < count; ++i)
			BufferIO::Write<uint32_t>(pbuf, 0);
		SEND(nullptr);
		ResendToOthers(TeamIndex(player));
		packets_cache.push_back(packet);
		break;
	}
	case MSG_MOVE: {
		pbufw = pbuf;
		pbuf += 4;
		/*CoreUtils::loc_info previous = */CoreUtils::ReadLocInfo(pbuf, false);
		CoreUtils::loc_info current = CoreUtils::ReadLocInfo(pbuf, false);
		player = current.controler;
		SEND(nullptr);
		ResendToTeam(TeamIndex(player));
		if (!(current.location & (LOCATION_GRAVE + LOCATION_OVERLAY)) && ((current.location & (LOCATION_DECK + LOCATION_HAND)) || (current.position & POS_FACEDOWN)))
			BufferIO::Write<uint32_t>(pbufw, 0);
		SEND(nullptr);
		ResendToOthers(TeamIndex(player));
		packets_cache.push_back(packet);
		break;
	}
	case MSG_SET: {
		BufferIO::Write<uint32_t>(pbuf, 0);
		SEND(nullptr);
		ResendToAll();
		packets_cache.push_back(packet);
		break;
	}
	case MSG_SPSUMMONING: {
		pbufw = pbuf;
		pbuf += 4;
		CoreUtils::loc_info current = CoreUtils::ReadLocInfo(pbuf, false);
		SEND(nullptr);
		if((current.position & POS_FACEDOWN) == 0) {
			ResendToAll();
		} else {
			auto player = current.controler;
			ResendToTeam(TeamIndex(player));
			BufferIO::Write<uint32_t>(pbufw, 0);
			SEND(nullptr);
			ResendToOthers(TeamIndex(player));
		}
		packets_cache.push_back(packet);
		break;
	}
	case MSG_DRAW: {
		player = BufferIO::Read<uint8_t>(pbuf);
		count = BufferIO::Read<uint32_t>(pbuf);
		pbufw = pbuf;
		SEND(nullptr);
		ResendToTeam(TeamIndex(player));
		for(uint32_t i = 0; i < count; ++i) {
			/*uint32_t code = */BufferIO::Read<uint32_t>(pbufw);
			uint32_t pos = BufferIO::Read<uint32_t>(pbufw);
			if(!(pos & POS_FACEUP)) {
				pbufw -= 8;
				BufferIO::Write<uint32_t>(pbufw, 0);
				pbufw += 4;
			}
		}
		SEND(nullptr);
		ResendToOthers(TeamIndex(player));
		packets_cache.push_back(packet);
		break;
	}
	case MSG_MISSED_EFFECT: {
		player = pbuf[0];
		SEND_TEAM(player);
		break;
	}
	case MSG_TAG_SWAP: {
		player = BufferIO::Read<uint8_t>(pbuf);
		/*uint32_t mcount = */BufferIO::Read<uint32_t>(pbuf);
		uint32_t ecount = BufferIO::Read<uint32_t>(pbuf);
		/*uint32_t pcount = */BufferIO::Read<uint32_t>(pbuf);
		uint32_t hcount = BufferIO::Read<uint32_t>(pbuf);
		pbufw = pbuf + 4;
		SEND(nullptr);
		ResendToTeam(TeamIndex(player));
		for (uint32_t i = 0; i < (hcount + ecount); ++i) {
			/*int code = */BufferIO::Read<uint32_t>(pbufw);
			int pos = BufferIO::Read<uint32_t>(pbufw);
			if(!(pos & POS_FACEUP)) {
				pbufw -= 8;
				BufferIO::Write<uint32_t>(pbufw, 0);
				pbufw += 4;
			}
		}
		SEND(nullptr);
		ResendToOthers(TeamIndex(player));
		packets_cache.push_back(packet);
		break;
	}
	case MSG_MATCH_KILL: {
		if(best_of > 1) {
			SEND(nullptr);
			ResendToAll();
		}
		break;
	}
	default: {
		SEND(nullptr);
		ResendToAll();
		packets_cache.push_back(packet);
		break;
	}
	}
}
#undef SEND

void GenericDuel::AfterParsing(const CoreUtils::Packet& packet, [[maybe_unused]] int& return_value, [[maybe_unused]] bool& record, [[maybe_unused]] bool& record_last) {
	const auto message = packet.message;
	int player;
	const auto* pbuf = packet.data();
	if(team_play) {
		switch(message) {
		case MSG_DRAW: case MSG_MOVE: case MSG_SHUFFLE_DECK: case MSG_SHUFFLE_EXTRA:
		case MSG_CONFIRM_DECKTOP: case MSG_DECK_TOP: case MSG_SWAP_GRAVE_DECK: case MSG_REVERSE_DECK:
			team_piles_dirty = true;
			break;
		default:
			break;
		}
	}
	switch(message) {
	case MSG_SHUFFLE_HAND:
	case MSG_DRAW: {
		player = BufferIO::Read<uint8_t>(pbuf);
		RefreshHand(player, 0x3781fff);
		break;
	}
	case MSG_SHUFFLE_EXTRA: {
		player = BufferIO::Read<uint8_t>(pbuf);
		RefreshExtra(player);
		break;
	}
	case MSG_SWAP_GRAVE_DECK: {
		player = BufferIO::Read<uint8_t>(pbuf);
		RefreshGrave(player);
		break;
	}
	case MSG_REVERSE_DECK: {
		for(uint8_t t = 0; t < team_count; ++t)
			PseudoRefreshDeck(t);
		break;
	}
	case MSG_SHUFFLE_SET_CARD: {
		int loc = BufferIO::Read<uint8_t>(pbuf);
		for(uint8_t t = 0; t < team_count; ++t)
			RefreshLocation(t, 0x3181fff, static_cast<uint8_t>(loc));
		break;
	}
	case MSG_NEW_TURN: {
		std::fill(std::begin(time_limit), std::end(time_limit), static_cast<uint16_t>(host_info.time_limit ? (host_info.time_limit + 5) : 0));
		turn_count++;
		break;
	}
	case MSG_DAMAGE_STEP_START:
	case MSG_DAMAGE_STEP_END:
	case MSG_SUMMONED:
	case MSG_SPSUMMONED:
	case MSG_FLIPSUMMONED:
	case MSG_NEW_PHASE:
	case MSG_CHAINED:
	case MSG_CHAIN_SOLVED:
	case MSG_CHAIN_END: {
		if(message == MSG_CHAIN_END){
			for(uint8_t t = 0; t < team_count; ++t)
				PseudoRefreshDeck(t);
		}
		for(uint8_t t = 0; t < team_count; ++t)
			RefreshMzone(t);
		if(message != MSG_DAMAGE_STEP_START && message != MSG_DAMAGE_STEP_END) {
			for(uint8_t t = 0; t < team_count; ++t)
				RefreshSzone(t);
		}
		if(message == MSG_NEW_PHASE || message == MSG_CHAINED || message == MSG_CHAIN_END) {
			for(uint8_t t = 0; t < team_count; ++t)
				RefreshHand(t);
		}
		break;
	}
	case MSG_MOVE: {
		pbuf += 4;
		CoreUtils::loc_info previous = CoreUtils::ReadLocInfo(pbuf, false);
		CoreUtils::loc_info current = CoreUtils::ReadLocInfo(pbuf, false);
		if (current.location != 0 && (current.location & 0x80) == 0 && (current.location != previous.location || previous.controler != current.controler))
			RefreshSingle(current.controler, current.location, current.sequence);
		break;
	}
	case MSG_POS_CHANGE: {
		int cc = pbuf[4];
		int cl = pbuf[5];
		int cs = pbuf[6];
		int pp = pbuf[7];
		int cp = pbuf[8];
		if((pp & POS_FACEDOWN) && (cp & POS_FACEUP))
			RefreshSingle(cc, cl, cs);
		break;
	}
	case MSG_SWAP: {
		pbuf += 4;
		CoreUtils::loc_info previous = CoreUtils::ReadLocInfo(pbuf, false);
		pbuf += 4;
		CoreUtils::loc_info current = CoreUtils::ReadLocInfo(pbuf, false);
		RefreshSingle(previous.controler, previous.location, previous.sequence);
		RefreshSingle(current.controler, current.location, current.sequence);
		break;
	}
	case MSG_TAG_SWAP: {
		player = BufferIO::Read<uint8_t>(pbuf);
		if(player == 0) {
			players.home_iterator++;
			if(players.home_iterator == players.home.end())
				players.home_iterator = players.home.begin();
			cur_player[player] = players.home_iterator->player;
		} else {
			players.opposing_iterator++;
			if(players.opposing_iterator == players.opposing.end())
				players.opposing_iterator = players.opposing.begin();
			cur_player[player] = players.opposing_iterator->player;
		}
		PseudoRefreshDeck(player);
		RefreshExtra(player);
		for(uint8_t t = 0; t < team_count; ++t)
			RefreshMzone(t, 0x3181fff);
		for(uint8_t t = 0; t < team_count; ++t)
			RefreshSzone(t, 0x3781fff);
		for(uint8_t t = 0; t < team_count; ++t)
			RefreshHand(t);
		break;
	}
	case MSG_RELOAD_FIELD: {
		for(uint8_t t = 0; t < team_count; ++t)
			RefreshExtra(t);
		break;
	}
	case MSG_MATCH_KILL: {
		if(best_of > 1) {
			match_kill = BufferIO::Read<uint32_t>(pbuf);
		}
		break;
	}
	}
}
#undef DATA
int GenericDuel::Analyze(CoreUtils::Packet packet) {
	int return_value = 0;
	if(team_play)
		TeamTrack(packet);
	replay_stream.clear();
	bool record = true;
	bool record_last = false;
	auto packetcpy = packet;
	BeforeParsing(packet, return_value, record, record_last);
	Sending(packet, return_value, record, record_last);
	AfterParsing(packet, return_value, record, record_last);
	// Team play: remember the prompt now waiting for an answer, in case the answer is rejected
	if(team_play && return_value == 1 && packet.message != MSG_RETRY) {
		team_last_prompt = packet;
		team_last_prompt_team = static_cast<int8_t>(last_response);
		team_retries = 0;
	}
	if(record)
		replay_stream.insert(record_last ? replay_stream.end() : replay_stream.begin(), std::move(packetcpy));
	new_replay.WriteStream(replay_stream);
	new_replay.Flush();
	return return_value;
}
// Partner prompts: whoever picks an action from an action menu, or activates something in a
// chain window, starts the next action. Passing a chain window ("No", often sent automatically
// by the client) starts nothing and must not take the action over from the teammate.
// Returns (team << 4) | duelist, or 0xff if this answer starts nothing.
uint8_t GenericDuel::TeamActionStarter(DuelPlayer* dp, const uint8_t* data, uint32_t len) {
	const auto answered = team_last_prompt.message;
	int32_t chain_pick = -1;
	if(answered == MSG_SELECT_CHAIN && len >= sizeof(chain_pick))
		std::memcpy(&chain_pick, data, sizeof(chain_pick));
	// "Use this effect?" starts a chain link too, unless an effect asks it while it resolves
	int32_t yes = 0;
	if(answered == MSG_SELECT_EFFECTYN && !team_active_link && len >= sizeof(yes))
		std::memcpy(&yes, data, sizeof(yes));
	if(answered != MSG_SELECT_IDLECMD && answered != MSG_SELECT_BATTLECMD && !(answered == MSG_SELECT_CHAIN && chain_pick >= 0) && !yes)
		return 0xff;
	const uint8_t team = TeamOfPlayer(dp);
	auto& members = TeamOf(team);
	for(size_t j = 0; j < members.size(); ++j) {
		if(members[j].player == dp)
			return static_cast<uint8_t>((team << 4) | j);
	}
	return 0xff;
}
// Tell the engine (and the replay) which teammate is acting: restrictions bind the duelist who acts
void GenericDuel::TeamSetActor(uint8_t actor) {
	if(actor == 0xff)
		return;
	last_replay.Write<uint8_t>(0, false);
	last_replay.Write<uint8_t>(actor, false);
	pduel->DuelSetTeamActor(static_cast<uint8_t>(actor >> 4), static_cast<uint8_t>(actor & 0xf));
}
void GenericDuel::GetResponse(DuelPlayer* dp, void* pdata, uint32_t len) {
	const uint8_t starter = team_play ? TeamActionStarter(dp, static_cast<const uint8_t*>(pdata), len) : 0xff;
	TeamSetActor(starter);
	last_replay.Write<uint8_t>(len, false);
	last_replay.WriteData(pdata, len);
	pduel->DuelSetResponse(pdata, len);
	GetAtPos(dp->type).player->state = 0xff;
	if(team_play) {
		// First answer wins: close the prompt for the teammate too
		const uint8_t team = TeamOfPlayer(dp);
		if(team_takeover_timer)
			event_del(team_takeover_timer);
		team_prompt_recipients.clear();
		// Undo: keep every answer; an answer to the turn team's action menu is a point to go back to
		const auto* bytes = static_cast<const uint8_t*>(pdata);
		team_responses.emplace_back(bytes, bytes + len);
		team_response_actors.push_back(starter);
		const auto answered = team_last_prompt.message;
		if((answered == MSG_SELECT_IDLECMD || answered == MSG_SELECT_BATTLECMD) && team == team_turn_player)
			team_undo_points.push_back({ team_responses.size() - 1, static_cast<int>(turn_count) });
		if(starter != 0xff)
			team_cur_owner[team] = static_cast<int8_t>(starter & 0xf);
		static constexpr uint8_t taken = MSG_TEAM_PROMPT_TAKEN;
		team_prompt_open = -1;
		// Tell everyone which teammate acted, for the duel log
		{
			auto& members = TeamOf(team);
			uint8_t actor[3] = { MSG_TEAM_ACTOR, team, 0xff };
			for(size_t j = 0; j < members.size(); ++j)
				if(members[j].player == dp)
					actor[2] = static_cast<uint8_t>(j);
			NetServer::SendBufferToPlayer(nullptr, STOC_GAME_MSG, actor, sizeof(actor));
			ResendToAll();
		}
		for(auto& teammate : TeamOf(team)) {
			// Nobody else was asked if the server answered, and stand-ins have nothing to close
			if(teammate.player == dp || !teammate.player->bev || IsAutoTeam(static_cast<int8_t>(team)))
				continue;
			// Only CTOS_TEAM_SYNC is accepted from them now, so a stale answer is dropped
			teammate.player->state = CTOS_TEAM_SYNC;
			++awaiting_team_sync[teammate.player];
			NetServer::SendPacketToPlayer(teammate.player, STOC_GAME_MSG, taken);
		}
	}
	/*if(host_info.time_limit) {
		int resp_type = dp->type < players.home_size ? 0 : 1;
		if(time_limit[resp_type] >= grace_period)
			time_limit[resp_type] -= grace_period;
		else time_limit[resp_type] = 0;
		event_del(etimer);
	}*/
	Process();
}
void GenericDuel::EndDuel() {
	if(!pduel)
		return;
	// Team play: a surrender can end the duel while a prompt is open. Forget it, or the takeover timer
	// would send that prompt to a client whose field is already cleared, and crash it.
	if(team_takeover_timer)
		event_del(team_takeover_timer);
	if(practice_timer)
		event_del(practice_timer);
	practice_answer.clear();
	team_prompt_open = -1;
	team_undo_pending = -1;
	team_prompt_recipients.clear();
	last_replay.EndRecord(0x1000);

	//in case of remaining packets, e.g. MSG_WIN
	auto oldbuffer = last_replay.GetSerializedBuffer();

	{
		replay_stream.emplace_back();
		auto& packet = replay_stream.back();
		packet.message = OLD_REPLAY_MODE;
		packet.buffer.swap(oldbuffer);
	}

	new_replay.WriteStream(replay_stream);
	new_replay.EndRecord();

	auto newbuffer = new_replay.GetSerializedBuffer();

	NetServer::SendBufferToPlayer(nullptr, STOC_NEW_REPLAY, newbuffer.data(), newbuffer.size());
	ResendToAll();

	NetServer::SendPacketToPlayer(nullptr, STOC_REPLAY);
	ResendToAll();
	pduel = nullptr;
}
void GenericDuel::WaitforResponse(uint8_t playerid) {
	last_response = playerid;
	static constexpr uint8_t msg = MSG_WAITING;
	NetServer::SendPacketToPlayer(nullptr, STOC_GAME_MSG, msg);
	if(team_play) {
		// Everyone except the prompted team is told to wait
		ResendToOthers(playerid);
		if(team_surrendered[playerid])
			ResendToTeam(playerid);
	} else {
		IteratePlayers([&player=cur_player[playerid]](DuelPlayer* dueler) {
			if(dueler != player)
				NetServer::ReSendToPlayer(dueler);
		});
	}
	if(host_info.time_limit) {
		STOC_TimeLimit sctl;
		sctl.player = RawTeam(playerid);
		sctl.left_time = std::max<int32_t>(time_limit[playerid] - 5, 0);
		NetServer::SendPacketToPlayer(nullptr, STOC_TIME_LIMIT, sctl);
		IteratePlayers(NetServer::ReSendToPlayer);
		grace_period = 0;
	}
	if(team_play) {
		team_prompt_open = static_cast<int8_t>(playerid);
		for(auto& dueler : TeamOf(playerid)) {
			if(!awaiting_team_sync.count(dueler.player) && TeamIsRecipient(dueler.player) && !team_surrendered[playerid])
				dueler.player->state = CTOS_RESPONSE;
		}
	} else {
		cur_player[playerid]->state = CTOS_RESPONSE;
	}
}
// ---------------------------------------------------------------- team play: partner prompts
// Turn, chain-link and owner bookkeeping, from the engine's messages
void GenericDuel::TeamTrack(const CoreUtils::Packet& packet) {
	const auto* d = packet.data();
	const auto size = packet.buff_size();
	switch(packet.message) {
	case MSG_NEW_TURN:
		if(size >= 1)
			team_turn_player = TeamIndex(d[0]);
		std::fill(std::begin(team_cur_owner), std::end(team_cur_owner), static_cast<int8_t>(-1));
		break;
	case MSG_NEW_PHASE:
		// Nobody has started anything in the new phase yet: its prompts are shared
		std::fill(std::begin(team_cur_owner), std::end(team_cur_owner), static_cast<int8_t>(-1));
		break;
	case MSG_CHAINING: {
		// code(4) loc_info(10) controller(1) location(1) sequence(4) description(8) chain count(4)
		if(size < 32)
			break;
		const uint8_t team = TeamIndex(d[14]) & 3;
		uint32_t count; std::memcpy(&count, d + 28, sizeof(count));
		// An effect nobody started (e.g. a mandatory trigger in a new phase) goes to whose card it is
		const auto owner = team_cur_owner[team];
		team_link_owner[count] = { team, owner >= 0 ? owner : TeamCardDuelist(team, d + 4) };
		team_active_link = count;
		break;
	}
	case MSG_TEAM_OUT:
		if(size >= 1)
			team_is_out[TeamIndex(d[0]) & 3] = true;
		break;
	case MSG_CHAIN_SOLVING:
		if(size >= 1)
			team_active_link = d[0];
		break;
	case MSG_CHAINED:
	case MSG_CHAIN_SOLVED:
		team_active_link = 0;
		break;
	case MSG_CHAIN_END:
		team_active_link = 0;
		team_link_owner.clear();
		break;
	default:
		break;
	}
}
// The duelist a card of `team` belongs to, or -1 if it is not theirs or cannot be found
int8_t GenericDuel::TeamCardDuelist(uint8_t team, const uint8_t* loc_info) const {
	// controller(1) location(1) sequence(4) position or material number(4)
	if(TeamIndex(loc_info[0]) != team)
		return -1;
	OCG_QueryInfo info{ QUERY_DUELIST, loc_info[0], loc_info[1] };
	std::memcpy(&info.seq, loc_info + 2, sizeof(info.seq));
	std::memcpy(&info.overlay_seq, loc_info + 6, sizeof(info.overlay_seq));
	uint32_t len = 0;
	const auto* buff = static_cast<const uint8_t*>(pduel->DuelQuery(&len, &info));
	uint32_t flag = 0;
	// size(2) flag(4) duelist(1)
	if(!buff || len < 7)
		return -1;
	std::memcpy(&flag, buff + 2, sizeof(flag));
	return flag == QUERY_DUELIST && buff[6] < 3 ? static_cast<int8_t>(buff[6]) : -1;
}
// The teammates a prompt to `team` belongs to, one bit each, or 0 if it is for the whole team
uint8_t GenericDuel::TeamPromptOwners(uint8_t team, const CoreUtils::Packet& packet) const {
	const auto* d = packet.data();
	const auto size = packet.buff_size();
	// Whose cards are listed: `count` entries of `step` bytes, with the card's place 4 bytes in
	auto holders = [&](size_t first, size_t step, uint32_t count, bool only_private) -> uint8_t {
		uint8_t mask = 0;
		for(uint32_t i = 0; i < count; ++i) {
			const auto pos = first + i * step + 4;
			if(pos + 10 > size)
				return 0;
			if(only_private && !(d[pos + 1] & (LOCATION_HAND | LOCATION_DECK | LOCATION_EXTRA)))
				return 0;
			const auto duelist = TeamCardDuelist(team, d + pos);
			if(duelist < 0)
				return 0;
			mask |= static_cast<uint8_t>(1u << duelist);
		}
		return mask;
	};
	uint32_t count = 0;
	switch(packet.message) {
	case MSG_SELECT_IDLECMD:
	case MSG_SELECT_BATTLECMD:
		return 0; // the action menus are always shared
	case MSG_SELECT_CHAIN:
		// player(1) special count(1) forced(1) timings(8) count(4), then code(4) place(10) text(8) mode(1):
		// a "chain?" window is for whoever has something to activate
		if(size < 15)
			return 0;
		std::memcpy(&count, d + 11, sizeof(count));
		return holders(15, 23, count, false);
	case MSG_SELECT_EFFECTYN:
		// The same for a single card with an effect to use
		if(!team_active_link) {
			if(const auto mask = holders(1, 22, 1, false))
				return mask;
		}
		break;
	default:
		break;
	}
	int8_t owner = team_cur_owner[team];
	if(team_active_link) {
		auto it = team_link_owner.find(team_active_link);
		owner = it != team_link_owner.end() && it->second.team == team ? it->second.duelist : -1;
	}
	if(owner >= 0)
		return static_cast<uint8_t>(1u << owner);
	// Nobody on the team started this (another team's effect asks, or a new phase): it is for the
	// teammate whose card it is about, if there is just one
	if(packet.message == MSG_SELECT_EFFECTYN)
		return holders(1, 22, 1, false);
	if(packet.message == MSG_SELECT_CARD && size >= 14) {
		// player(1) cancelable(1) min(4) max(4) count(4), then code(4) place(10)
		std::memcpy(&count, d + 10, sizeof(count));
		const auto mask = holders(14, 14, count, true);
		return (mask & (mask - 1)) ? 0 : mask;
	}
	return 0;
}
// TeamPromptOwners without those who left the duel; `named` is the first of them
uint8_t GenericDuel::TeamPromptAudience(uint8_t team, const CoreUtils::Packet& packet, uint8_t& named) {
	uint8_t owners = TeamPromptOwners(team, packet);
	const auto& members = TeamOf(team);
	for(uint8_t j = 3; j-- > 0;) {
		if(!((owners >> j) & 1))
			continue;
		if(j >= members.size() || !members[j].player->bev)
			owners &= static_cast<uint8_t>(~(1u << j));
		else
			named = j;
	}
	return owners;
}
void GenericDuel::StartTeamTakeover() {
	if(NetServer::muted)
		return;
	if(!team_takeover_timer)
		team_takeover_timer = event_new(NetServer::GetEventBase(), -1, EV_TIMEOUT, TeamTakeoverTimer, this);
	timeval delay{ 30, 0 };
	event_add(team_takeover_timer, &delay);
}
// Send a prompt to its owners, and to their teammates unless a teammate chose to hide prompts that
// are not theirs. A hidden teammate is told to wait, and gets the prompt if the owner has not
// answered within 30 seconds.
void GenericDuel::SendTeamPrompt(uint8_t team, const CoreUtils::Packet& packet) {
	if(IsAutoTeam(static_cast<int8_t>(team))) {
		PracticeRespond(team, packet);
		return;
	}
	uint8_t owner = 0; // the one to name while the others wait
	const uint8_t owners = TeamPromptAudience(team, packet, owner);
	auto& members = TeamOf(team);
	team_prompt_recipients.clear();
	std::vector<DuelPlayer*> waiting;
	for(size_t j = 0; j < members.size(); ++j) {
		auto* p = members[j].player;
		auto pref = team_show_partner.find(p);
		const bool shows_partner = pref == team_show_partner.end() || pref->second;
		if(!owners || ((owners >> j) & 1) || shows_partner)
			team_prompt_recipients.insert(p);
		else
			waiting.push_back(p);
	}
	WaitforResponse(team);
	NetServer::SendCoreUtilsPacketToPlayer(nullptr, STOC_GAME_MSG, packet);
	for(auto* p : team_prompt_recipients)
		NetServer::ReSendToPlayer(p);
	if(waiting.empty()) {
		team_prompt_recipients.clear();
		if(team_takeover_timer)
			event_del(team_takeover_timer);
		return;
	}
	uint8_t wait[2] = { MSG_TEAM_PROMPT_WAIT, owner };
	NetServer::SendBufferToPlayer(nullptr, STOC_GAME_MSG, wait, sizeof(wait));
	for(auto* p : waiting)
		NetServer::ReSendToPlayer(p);
	StartTeamTakeover();
}
void GenericDuel::TeamTakeoverTimer(evutil_socket_t, short, void* arg) {
	static_cast<GenericDuel*>(arg)->TeamTakeover();
}
// The prompt's owner did not answer in time: offer it to the rest of the team
void GenericDuel::TeamTakeover() {
	if(!pduel || team_prompt_open < 0 || team_prompt_recipients.empty() || team_undo_pending >= 0)
		return;
	const uint8_t team = static_cast<uint8_t>(team_prompt_open);
	for(auto& dueler : TeamOf(team)) {
		auto* p = dueler.player;
		if(team_prompt_recipients.count(p))
			continue;
		team_prompt_recipients.insert(p);
		if(!awaiting_team_sync.count(p))
			p->state = CTOS_RESPONSE;
		static constexpr uint8_t takeover = MSG_TEAM_TAKEOVER;
		NetServer::SendPacketToPlayer(p, STOC_GAME_MSG, takeover);
		NetServer::SendCoreUtilsPacketToPlayer(p, STOC_GAME_MSG, team_last_prompt);
	}
}
void GenericDuel::PracticeRespond(uint8_t team, const CoreUtils::Packet& packet) {
	const auto* d = packet.data();
	const auto size = packet.buff_size();
	if(IsMulti() && team_surrendered[team] && AnswerForLeavingTeam(packet)) {
		WaitforResponse(team);
		SchedulePracticeAnswer();
		return;
	}
	int32_t answer;
	switch(packet.message) {
	case MSG_SELECT_IDLECMD:
		// The message ends with: can go to Battle Phase, can go to End Phase, can shuffle
		answer = (size >= 3 && d[size - 2]) ? 7 : 6;
		break;
	case MSG_SELECT_BATTLECMD:
		// The message ends with: can go to Main Phase 2, can go to End Phase
		answer = (size >= 2 && d[size - 1]) ? 3 : 2;
		break;
	case MSG_SELECT_CHAIN:
		// player, special count, forced: pass unless a chain is forced
		answer = (size >= 3 && d[2]) ? 0 : -1;
		break;
	default:
		// Anything else the empty team would decide (e.g. "your opponent chooses"): the practising team answers
		// (or, for a team that gave up, the next team still playing)
		for(uint8_t i = 1; i < team_count; ++i) {
			const auto next = static_cast<uint8_t>((team + i) % team_count);
			if(!IsAutoTeam(static_cast<int8_t>(next)) && !team_is_out[next]) {
				SendTeamPrompt(next, packet);
				break;
			}
		}
		return;
	}
	WaitforResponse(team);
	const auto* bytes = reinterpret_cast<const uint8_t*>(&answer);
	practice_answer.assign(bytes, bytes + sizeof(answer));
	SchedulePracticeAnswer();
}
// A team that gave up leaves at the engine's next check. Until then its choices are the plainest legal
// ones: asking another team would show them a prompt about cards that are not theirs.
bool GenericDuel::AnswerForLeavingTeam(const CoreUtils::Packet& packet) {
	const auto* d = packet.data();
	const auto* const end = d + packet.buff_size();
	std::vector<uint8_t> out;
	auto put = [&out](auto value) {
		const auto* bytes = reinterpret_cast<const uint8_t*>(&value);
		out.insert(out.end(), bytes, bytes + sizeof(value));
	};
	auto put_first = [&put](uint32_t count) {
		put(int32_t{ 0 });
		put(count);
		for(uint32_t i = 0; i < count; ++i)
			put(i);
	};
	++d; // the team asked
	// Cancelling can lead back to an earlier choice (the materials of a Fusion Summon: to the monster), so that
	// is done once. If the choices still do not end, other cards are tried.
	const uint32_t tries = team_auto_choices++;
	const uint32_t shift = tries > 30 ? tries * 7 : 0;
	auto cancels = [this](bool cancelable) { return cancelable && !std::exchange(team_auto_cancelled, true); };
	switch(packet.message) {
	case MSG_SELECT_EFFECTYN:
	case MSG_SELECT_YESNO:
	case MSG_SELECT_OPTION:
	case MSG_ANNOUNCE_NUMBER:
		put(int32_t{ 0 });
		break;
	case MSG_SELECT_CARD:
	case MSG_SELECT_TRIBUTE: {
		const bool cancelable = BufferIO::Read<uint8_t>(d) != 0;
		const auto min = std::max<uint32_t>(1, BufferIO::Read<uint32_t>(d));
		if(cancels(cancelable))
			put(int32_t{ -1 });
		else if(packet.message == MSG_SELECT_CARD) {
			BufferIO::Read<uint32_t>(d);
			const auto count = BufferIO::Read<uint32_t>(d);
			put(int32_t{ 0 });
			put(min);
			for(uint32_t i = 0; i < min; ++i)
				put(count ? (i + shift) % count : 0u);
		} else {
			// Some monsters count as two Tributes: as many as it takes
			BufferIO::Read<uint32_t>(d);
			const auto count = BufferIO::Read<uint32_t>(d);
			uint32_t taken = 0;
			for(uint32_t worth = 0; taken < count && worth < min; ++taken) {
				d += 10; // code, team, location, sequence
				worth += BufferIO::Read<uint8_t>(d);
			}
			put_first(taken);
		}
		break;
	}
	case MSG_SELECT_UNSELECT_CARD: {
		const bool finishable = BufferIO::Read<uint8_t>(d) != 0;
		const bool cancelable = BufferIO::Read<uint8_t>(d) != 0;
		if(finishable || cancels(cancelable))
			put(int32_t{ -1 });
		else {
			BufferIO::Read<uint32_t>(d);
			BufferIO::Read<uint32_t>(d);
			const auto count = BufferIO::Read<uint32_t>(d); // after these come the chosen ones, to take back
			put(int32_t{ 1 });
			put(count ? shift % count : 0u);
		}
		break;
	}
	case MSG_SELECT_COUNTER: {
		BufferIO::Read<uint16_t>(d);
		int left = BufferIO::Read<uint16_t>(d);
		for(auto count = BufferIO::Read<uint32_t>(d); count > 0; --count) {
			d += 7; // code, team, location, sequence
			const int used = std::min<int>(left, BufferIO::Read<uint16_t>(d));
			put(static_cast<int16_t>(used));
			left -= used;
		}
		break;
	}
	case MSG_SELECT_SUM: {
		// The first cards that add up (see SelectSum in the engine); a card can be worth one of two amounts
		const bool or_more = BufferIO::Read<uint8_t>(d) != 0;
		const auto wanted = static_cast<int>(BufferIO::Read<uint32_t>(d));
		const auto min = BufferIO::Read<uint32_t>(d), max = BufferIO::Read<uint32_t>(d);
		auto read_worth = [&d] {
			std::vector<uint32_t> worth(BufferIO::Read<uint32_t>(d));
			for(auto& value : worth) {
				d += 14; // code, position on the field
				value = BufferIO::Read<uint32_t>(d);
			}
			return worth;
		};
		const auto must = read_worth(), cards = read_worth();
		std::vector<uint32_t> chosen;
		auto adds_up = [&] {
			auto all = must;
			for(const auto i : chosen)
				all.push_back(cards[i]);
			if(or_more) {
				int most = 0, least = 0, smallest = std::numeric_limits<int>::max();
				for(const auto value : all) {
					const int a = value & 0xffff, b = value >> 16;
					const int low = b ? std::min(a, b) : a;
					most += std::max(a, b);
					least += low;
					smallest = std::min(smallest, low);
				}
				return !all.empty() && most >= wanted && least - smallest < wanted;
			}
			if(chosen.size() < min || chosen.size() > max)
				return false;
			std::set<int> sums{ 0 };
			for(const auto value : all) {
				std::set<int> next;
				for(const auto sum : sums) {
					next.insert(sum + static_cast<int>(value & 0xffff));
					if(value >> 16)
						next.insert(sum + static_cast<int>(value >> 16));
				}
				sums = std::move(next);
			}
			return sums.count(wanted) != 0;
		};
		int tries = 20000;
		std::function<bool(uint32_t)> search = [&](uint32_t from) {
			if(adds_up())
				return true;
			if(!or_more && chosen.size() >= max)
				return false;
			for(auto i = from; i < cards.size() && --tries > 0; ++i) {
				chosen.push_back(i);
				if(search(i + 1))
					return true;
				chosen.pop_back();
			}
			return false;
		};
		if(!search(0))
			return false;
		put(int32_t{ 0 });
		put(static_cast<uint32_t>(chosen.size()));
		for(const auto i : chosen)
			put(i);
		break;
	}
	case MSG_ANNOUNCE_RACE:
	case MSG_ANNOUNCE_ATTRIB: {
		const bool race = packet.message == MSG_ANNOUNCE_RACE;
		int count = BufferIO::Read<uint8_t>(d);
		auto open = race ? BufferIO::Read<uint64_t>(d) : BufferIO::Read<uint32_t>(d);
		uint64_t picked = 0;
		for(; count > 0 && open; --count) {
			const auto lowest = open & (~open + 1);
			picked |= lowest;
			open ^= lowest;
		}
		if(race)
			put(picked);
		else
			put(static_cast<uint32_t>(picked));
		break;
	}
	case MSG_ROCK_PAPER_SCISSORS:
		put(int32_t{ 1 });
		break;
	case MSG_SELECT_POSITION: {
		BufferIO::Read<uint32_t>(d);
		const auto positions = BufferIO::Read<uint8_t>(d);
		put(static_cast<uint32_t>(positions & (~positions + 1)));
		break;
	}
	case MSG_SELECT_PLACE:
	case MSG_SELECT_DISFIELD: {
		const auto count = std::max<uint8_t>(1, BufferIO::Read<uint8_t>(d));
		BufferIO::Read<uint32_t>(d);
		int found = 0;
		for(auto teams = BufferIO::Read<uint8_t>(d); teams > 0 && d + 3 <= end; --teams) {
			const auto side = BufferIO::Read<uint8_t>(d);
			const auto blocked = BufferIO::Read<uint16_t>(d);
			for(uint8_t zone = 0; zone < 16 && found < count; ++zone) {
				if(zone == 7 || (blocked & (1 << zone)))
					continue;
				put(side);
				put(static_cast<uint8_t>(zone < 8 ? LOCATION_MZONE : LOCATION_SZONE));
				put(static_cast<uint8_t>(zone % 8));
				++found;
			}
		}
		if(found < count)
			return false;
		break;
	}
	case MSG_SORT_CARD:
	case MSG_SORT_CHAIN:
		put(int8_t{ -1 });
		break;
	default:
		return false; // declaring a card: the next team does that, and sees nothing hidden
	}
	practice_answer = std::move(out);
	return true;
}
void GenericDuel::SchedulePracticeAnswer() {
	if(NetServer::muted) {
		practice_answer.clear();
		return; // rebuilding the duel for an undo: the answers are fed directly
	}
	if(!practice_timer)
		practice_timer = event_new(NetServer::GetEventBase(), -1, EV_TIMEOUT, PracticeTimer, this);
	// Nobody is meant to watch the choices of a team that gave up
	const bool leaving = team_prompt_open >= 0 && team_surrendered[team_prompt_open];
	timeval delay{ 0, leaving ? 20000 : 300000 };
	event_add(practice_timer, &delay);
}
void GenericDuel::PracticeTimer(evutil_socket_t, short, void* arg) {
	auto* sd = static_cast<GenericDuel*>(arg);
	if(!sd->pduel || sd->practice_answer.empty() || !sd->IsAutoTeam(sd->team_prompt_open))
		return; // the prompt is gone (duel over, or the duel was rebuilt)
	auto answer = std::move(sd->practice_answer);
	sd->practice_answer.clear();
	sd->GetResponse(sd->TeamOf(static_cast<uint8_t>(sd->team_prompt_open)).front().player, answer.data(), static_cast<uint32_t>(answer.size()));
}
void GenericDuel::TeamPromptPref(DuelPlayer* dp, uint8_t show) {
	auto pref = team_show_partner.find(dp);
	const bool before = pref == team_show_partner.end() || pref->second;
	team_show_partner[dp] = show != 0;
	if(before == (show != 0) || !team_play || !pduel || team_prompt_open < 0 || team_undo_pending >= 0)
		return;
	// The prompt that is open right now follows the new setting too
	const uint8_t team = static_cast<uint8_t>(team_prompt_open);
	auto& members = TeamOf(team);
	const auto seat = std::find_if(members.begin(), members.end(), [dp](const auto& member) { return member.player == dp; });
	if(seat == members.end() || IsAutoTeam(static_cast<int8_t>(team)))
		return;
	if(show) {
		if(TeamIsRecipient(dp))
			return;
		team_prompt_recipients.insert(dp);
		if(!awaiting_team_sync.count(dp))
			dp->state = CTOS_RESPONSE;
		NetServer::SendCoreUtilsPacketToPlayer(dp, STOC_GAME_MSG, team_last_prompt);
		return;
	}
	uint8_t owner = 0;
	const uint8_t owners = TeamPromptAudience(team, team_last_prompt, owner);
	if(!owners || ((owners >> (seat - members.begin())) & 1) || !TeamIsRecipient(dp))
		return;
	if(team_prompt_recipients.empty()) {
		for(auto& member : members)
			team_prompt_recipients.insert(member.player);
	}
	team_prompt_recipients.erase(dp);
	dp->state = CTOS_TEAM_SYNC;
	++awaiting_team_sync[dp];
	static constexpr uint8_t taken = MSG_TEAM_PROMPT_TAKEN;
	NetServer::SendPacketToPlayer(dp, STOC_GAME_MSG, taken);
	uint8_t wait[2] = { MSG_TEAM_PROMPT_WAIT, owner };
	NetServer::SendBufferToPlayer(dp, STOC_GAME_MSG, wait, sizeof(wait));
	StartTeamTakeover();
}

// ---------------------------------------------------------------- team play: undo
void GenericDuel::TeamNewCard(OCG_NewCardInfo info) {
	team_recipe_cards.push_back(info);
	pduel->DuelNewCard(&info);
}
void GenericDuel::TeamSendToAll(void* buffer, size_t len) {
	NetServer::SendBufferToPlayer(nullptr, STOC_GAME_MSG, buffer, len);
	ResendToAll();
}
void GenericDuel::TeamUndo(DuelPlayer* dp, uint8_t kind) {
	if(!team_play || !pduel)
		return;
	const uint8_t team = TeamOfPlayer(dp);
	uint8_t actor = 0xff;
	{
		auto& members = TeamOf(team);
		for(size_t j = 0; j < members.size(); ++j)
			if(members[j].player == dp)
				actor = static_cast<uint8_t>(j);
	}
	if(actor == 0xff)
		return; // observers cannot ask or answer
	if(kind == 0) {
		// Only the turn team, while its action menu is open, and only for this turn's actions
		if(team_undo_pending >= 0 || team != team_turn_player || team_prompt_open != team)
			return;
		const auto open = team_last_prompt.message;
		if(open != MSG_SELECT_IDLECMD && open != MSG_SELECT_BATTLECMD)
			return;
		if(team_undo_points.empty() || team_undo_points.back().turn != turn_count) {
			uint8_t nothing[4] = { MSG_TEAM_UNDO, TEAM_UNDO_NOTHING, team, actor };
			NetServer::SendBufferToPlayer(dp, STOC_GAME_MSG, nothing, sizeof(nothing));
			return;
		}
		if(!host_info.undo_ask) {
			TeamUndoNow(team, actor);
			return;
		}
		team_undo_pending = static_cast<int8_t>(team);
		team_undo_accepted = 0;
		team_undo_actor = actor;
		// Freeze the requesting team until the opponents decide
		if(team_takeover_timer)
			event_del(team_takeover_timer);
		for(auto& dueler : TeamOf(team)) // a confirmation still on its way must get through
			dueler.player->state = awaiting_team_sync.count(dueler.player) ? CTOS_TEAM_SYNC : 0xff;
		uint8_t ask[4] = { MSG_TEAM_UNDO, TEAM_UNDO_ASK, team, actor };
		NetServer::SendBufferToPlayer(nullptr, STOC_GAME_MSG, ask, sizeof(ask));
		for(uint8_t i = 0; i < team_count; ++i) {
			if(i != team && !team_is_out[i] && !team_surrendered[i])
				ResendToTeam(i);
		}
		ask[1] = TEAM_UNDO_WAITING;
		NetServer::SendBufferToPlayer(nullptr, STOC_GAME_MSG, ask, sizeof(ask));
		for(auto& dueler : TeamOf(team))
			NetServer::ReSendToPlayer(dueler);
		// Practice: there is nobody to ask, the stand-in accepts
		if(practice && PracticeTeam() == 1 - team)
			TeamUndo(&practice_bot, 1);
		return;
	}
	// An answer from the opposing team
	if(team_undo_pending < 0 || team == team_undo_pending || (kind != 1 && kind != 2))
		return;
	if(IsMulti()) {
		// Every opposing team still playing has to agree; one refusal is enough to reject
		if(team_is_out[team] || team_surrendered[team])
			return;
		team_undo_accepted |= 1 << team;
		if(kind == 1) {
			for(uint8_t i = 0; i < team_count; ++i) {
				if(i != team_undo_pending && !team_is_out[i] && !team_surrendered[i] && !(team_undo_accepted & (1 << i)))
					return;
			}
		}
	}
	const uint8_t requester = static_cast<uint8_t>(team_undo_pending);
	team_undo_pending = -1;
	uint8_t result[4] = { MSG_TEAM_UNDO, static_cast<uint8_t>(kind == 1 ? TEAM_UNDO_ACCEPTED : TEAM_UNDO_REJECTED), team, actor };
	TeamSendToAll(result, sizeof(result));
	if(kind == 2) {
		// Rejected: give the requesting team its action menu back
		SendTeamPrompt(requester, team_last_prompt);
		return;
	}
	TeamUndoNow(requester, team_undo_actor);
}
void GenericDuel::TeamUndoNow(uint8_t team, uint8_t actor) {
	const auto point = team_undo_points.back().response;
	team_undo_points.pop_back();
	// The clocks go on: the rebuilt duel starts its turns again, which would give everyone the full time
	uint16_t clocks[sizeof(time_limit) / sizeof(*time_limit)];
	std::copy(std::begin(time_limit), std::end(time_limit), std::begin(clocks));
	TeamRebuildTo(point);
	std::copy(std::begin(clocks), std::end(clocks), std::begin(time_limit));
	TeamResync(team, actor);
	// Taking back the action that defeated a team brings it back, but its players may have left since
	if(!IsMulti())
		return;
	for(uint8_t i = 0; i < team_count && pduel; ++i) {
		const auto& members = TeamOf(i);
		if(std::none_of(members.begin(), members.end(), [](const auto& dueler) { return dueler.player && dueler.player->bev; }))
			SurrenderTeam(i, 4);
	}
}
// A team gave up while an undo was being decided: the undo is off
void GenericDuel::CancelUndo() {
	if(team_undo_pending < 0)
		return;
	const uint8_t requester = static_cast<uint8_t>(team_undo_pending);
	team_undo_pending = -1;
	uint8_t result[4] = { MSG_TEAM_UNDO, TEAM_UNDO_REJECTED, requester, 0xff };
	TeamSendToAll(result, sizeof(result));
	if(!team_surrendered[requester])
		SendTeamPrompt(requester, team_last_prompt);
}
// Rebuild the duel from its recipe and replay the first `responses` answers, without sending anything.
// The engine is deterministic (same seed, cards and answers), so this lands exactly where the duel
// was when that answer was about to be given.
void GenericDuel::TeamRebuildTo(size_t responses) {
	NetServer::muted = true;
	if(team_takeover_timer)
		event_del(team_takeover_timer);
	packets_cache.clear();
	replay_stream.clear();
	turn_count = 0;
	players.home_iterator = players.home.begin();
	players.opposing_iterator = players.opposing.end() - 1;
	cur_player[0] = players.home_iterator->player;
	cur_player[1] = players.opposing_iterator->player;
	std::fill(std::begin(team_is_out), std::end(team_is_out), false);
	team_prompt_open = -1; // awaiting_team_sync stays: those confirmations still arrive
	team_piles_dirty = false;
	team_last_prompt_team = -1;
	team_retries = 0;
	std::fill(std::begin(team_cur_owner), std::end(team_cur_owner), static_cast<int8_t>(-1));
	team_link_owner.clear();
	team_active_link = 0;
	team_prompt_recipients.clear();
	team_turn_player = 0;
	last_replay.TruncateRecord(team_last_replay_size);
	new_replay.TruncateRecord(team_new_replay_size);
	pduel = mainGame->SetupDuel(team_recipe_opts, static_cast<uint8_t>(team_count));
	for(auto info : team_recipe_cards)
		pduel->DuelNewCard(&info);
	packets_cache.emplace_back(team_start_buf.data(), team_start_buf.size());
	for(uint8_t t = 0; t < team_count; ++t)
		RefreshExtra(t);
	replay_stream.clear();
	pduel->StartDuel();
	size_t fed = 0;
	for(auto& point : team_surrenders)
		point.response = std::min(point.response, responses);
	size_t given_up = 0;
	auto give_up = [&] {
		for(; given_up < team_surrenders.size() && team_surrenders[given_up].response <= fed; ++given_up)
			RecordSurrender(team_surrenders[given_up].team);
	};
	for(;;) {
		const auto engFlag = pduel->DuelProcess();
		int stop = 0;
		for(auto& message : CoreUtils::ParseMessages(pduel.get())) {
			stop = Analyze(std::move(message));
			if(stop)
				break;
		}
		if(team_piles_dirty && stop != 2) {
			team_piles_dirty = false;
			RefreshTeamPiles();
		}
		if(stop == 1) {
			give_up();
			if(fed >= responses)
				break;
			TeamSetActor(team_response_actors[fed]);
			auto& answer = team_responses[fed++];
			last_replay.Write<uint8_t>(static_cast<uint8_t>(answer.size()), false);
			last_replay.WriteData(answer.data(), answer.size());
			pduel->DuelSetResponse(answer.data(), static_cast<uint32_t>(answer.size()));
			continue;
		}
		if(stop == 2 || engFlag == OCG_DUEL_STATUS_END)
			break;
	}
	team_responses.resize(std::min(team_responses.size(), responses));
	team_response_actors.resize(team_responses.size());
	NetServer::muted = false;
}
// After a rebuild: every client clears its field and catches up on the rewound duel from its own
// seat, then gets its private cards and the open prompt again
void GenericDuel::TeamResync(uint8_t team, uint8_t actor) {
	uint8_t reset[4] = { MSG_TEAM_UNDO, TEAM_UNDO_RESET, 0, 0 };
	TeamSendToAll(reset, sizeof(reset));
	auto catchup = [this](DuelPlayer* p, uint8_t seat) {
		char on = 1;
		NetServer::SendPacketToPlayer(p, STOC_CATCHUP, on);
		auto start = team_start_buf;
		start[1] = seat;
		NetServer::SendBufferToPlayer(p, STOC_GAME_MSG, start);
		for(size_t i = 1; i < packets_cache.size(); ++i)
			NetServer::SendCoreUtilsPacketToPlayer(p, STOC_GAME_MSG, packets_cache[i]);
		char off = 0;
		NetServer::SendPacketToPlayer(p, STOC_CATCHUP, off);
	};
	for(uint8_t i = 0; i < team_count; ++i) {
		for(auto& dueler : TeamOf(i))
			catchup(dueler.player, IsMulti() ? 0x20 | i : i);
	}
	for(auto* obs : observers)
		catchup(obs, team_start_buf[1]);
	for(uint8_t t = 0; t < team_count; ++t)
		RefreshMzone(t);
	for(uint8_t t = 0; t < team_count; ++t)
		RefreshSzone(t);
	for(uint8_t t = 0; t < team_count; ++t)
		RefreshHand(t);
	// The catch-up hides face-down banished cards from everyone: their own team may look at them
	for(uint8_t t = 0; t < team_count; ++t)
		RefreshLocation(t, 0x381fff, LOCATION_REMOVED);
	RefreshTeamPiles();
	uint8_t done[4] = { MSG_TEAM_UNDO, TEAM_UNDO_DONE, team, actor };
	TeamSendToAll(done, sizeof(done));
	if(team_last_prompt_team >= 0)
		SendTeamPrompt(static_cast<uint8_t>(team_last_prompt_team), team_last_prompt);
}
void GenericDuel::TeamSync(DuelPlayer* dp) {
	const auto owed = awaiting_team_sync.find(dp);
	// Beaten to it more than once: only the last confirmation puts them in step. After an earlier one
	// an answer to a prompt that is already closed may still follow, and would count for the next.
	if(!team_play || owed == awaiting_team_sync.end() || --owed->second > 0)
		return;
	awaiting_team_sync.erase(owed);
	// Their client is now in step with the server: let them answer any prompt open for their team
	const uint8_t team = TeamOfPlayer(dp);
	dp->state = (team_undo_pending < 0 && team_prompt_open == team && TeamIsRecipient(dp)) ? CTOS_RESPONSE : 0xff;
}
void GenericDuel::TimeConfirm([[maybe_unused]] DuelPlayer* dp) {
	return;
	/*if(host_info.time_limit == 0)
		return;
	if(dp != cur_player[last_response])
		return;
	cur_player[last_response]->state = CTOS_RESPONSE;
	grace_period = 0;
	timeval timeout = {1, 0};
	event_add(etimer, &timeout);*/
}
void GenericDuel::RefreshMzone(uint8_t player, uint32_t flag) {
	RefreshLocation(player, flag, LOCATION_MZONE);
}
void GenericDuel::RefreshSzone(uint8_t player, uint32_t flag) {
	RefreshLocation(player, flag, LOCATION_SZONE);
}
void GenericDuel::RefreshTeamPiles() {
	if(!team_play)
		return;
	for(uint8_t p = 0; p < team_count; ++p) {
		RefreshLocation(p, QUERY_DUELIST, LOCATION_DECK);
		RefreshExtra(p);
	}
}
void GenericDuel::RefreshHand(uint8_t player, uint32_t flag) {
	RefreshLocation(player, flag, LOCATION_HAND);
}
void GenericDuel::RefreshGrave(uint8_t player, uint32_t flag) {
	RefreshLocation(player, flag, LOCATION_GRAVE);
}
void GenericDuel::RefreshExtra(uint8_t player, uint32_t flag) {
	RefreshLocation(player, flag, LOCATION_EXTRA);
}
void GenericDuel::RefreshLocation(uint8_t player, uint32_t flag, uint8_t location) {
	player = TeamIndex(player);
	std::vector<uint8_t> buffer;
	BufferIO::insert_value<uint8_t>(buffer, MSG_UPDATE_DATA);
	BufferIO::insert_value<uint8_t>(buffer, RawTeam(player));
	BufferIO::insert_value<uint8_t>(buffer, location);
	uint32_t len = 0;
	if(team_play)
		flag |= QUERY_DUELIST; // clients need each hand card's duelist tag to split the team hand
	OCG_QueryInfo info{ flag, player, location };
	auto* buff = static_cast<uint8_t*>(pduel->DuelQueryLocation(&len, &info));
	if(len == 0)
		return;
	CoreUtils::QueryStream query(buff);
	query.GenerateBuffer(buffer, false);
	replay_stream.emplace_back(buffer.data(), buffer.size() - 1);
	buffer.resize(3);
	query.GenerateBuffer(buffer, true);
	NetServer::SendBufferToPlayer(nullptr, STOC_GAME_MSG, buffer);
	ResendToTeam(TeamIndex(player));
	buffer.resize(3);
	query.GeneratePublicBuffer(buffer);
	NetServer::SendBufferToPlayer(nullptr, STOC_GAME_MSG, buffer);
	ResendToOthers(player);
	packets_cache.emplace_back(buffer.data(), buffer.size());
}
void GenericDuel::RefreshSingle(uint8_t player, uint8_t location, uint8_t sequence, uint32_t flag) {
	player = TeamIndex(player);
	std::vector<uint8_t> buffer;
	BufferIO::insert_value<uint8_t>(buffer, MSG_UPDATE_CARD);
	BufferIO::insert_value<uint8_t>(buffer, RawTeam(player));
	BufferIO::insert_value<uint8_t>(buffer, location);
	BufferIO::insert_value<uint8_t>(buffer, sequence);
	uint32_t len = 0;
	if(team_play)
		flag |= QUERY_DUELIST;
	OCG_QueryInfo info{ flag, player, location, sequence };
	auto* buff = static_cast<uint8_t*>(pduel->DuelQuery(&len, &info));
	if(buff == nullptr)
		return;
	CoreUtils::Query query(buff);
	query.GenerateBuffer(buffer, false, false);
	replay_stream.emplace_back(buffer.data(), buffer.size() - 1);
	buffer.resize(4);
	query.GenerateBuffer(buffer, false, true);
	NetServer::SendBufferToPlayer(nullptr, STOC_GAME_MSG, buffer);
	ResendToTeam(TeamIndex(player));
	buffer.resize(4);
	query.GenerateBuffer(buffer, true, true);
	NetServer::SendBufferToPlayer(nullptr, STOC_GAME_MSG, buffer);
	ResendToOthers(player);
	packets_cache.emplace_back(buffer.data(), buffer.size());
}
void GenericDuel::PseudoRefreshDeck(uint8_t player, uint32_t flag) {
	player = TeamIndex(player);
	std::vector<uint8_t> buffer;
	BufferIO::insert_value<uint8_t>(buffer, MSG_UPDATE_DATA);
	BufferIO::insert_value<uint8_t>(buffer, RawTeam(player));
	BufferIO::insert_value<uint8_t>(buffer, LOCATION_DECK);
	uint32_t len = 0;
	OCG_QueryInfo info{ flag, player, LOCATION_DECK };
	auto buff = pduel->DuelQueryLocation(&len, &info);
	if(len == 0)
		return;
	buffer.resize(buffer.size() + len);
	memcpy(&buffer[3], buff, len);
	replay_stream.emplace_back(buffer.data(), buffer.size() - 1);
}
void GenericDuel::GenericTimer([[maybe_unused]] evutil_socket_t fd, [[maybe_unused]] short events, void* arg) {
	GenericDuel* sd = static_cast<GenericDuel*>(arg);
	if(sd->IsMulti()) {
		const auto team = sd->team_prompt_open;
		if(!sd->pduel || !sd->host_info.time_limit || team < 0 || sd->IsAutoTeam(team))
			return; // it also runs while the opponents decide about an undo
		if(sd->grace_period >= 0)
			sd->grace_period--;
		else if(sd->time_limit[team] == 0 || --sd->time_limit[team] == 0)
			sd->SurrenderTeam(static_cast<uint8_t>(team), 3);
		return;
	}
	// Team play: the team's clock runs while its prompt is open, whoever of the team was asked
	const bool waiting = sd->last_response < 2 && (sd->team_play
		? sd->pduel && sd->host_info.time_limit && sd->team_prompt_open == sd->last_response && !sd->IsAutoTeam(sd->team_prompt_open)
		: sd->cur_player[sd->last_response]->state == CTOS_RESPONSE);
	if(waiting) {
		if(sd->grace_period >= 0) {
			sd->grace_period--;
			return;
		}
		sd->time_limit[sd->last_response]--;
		if(sd->time_limit[sd->last_response] <= 0) {
			uint8_t wbuf[3];
			uint8_t player = sd->last_response;
			wbuf[0] = MSG_WIN;
			wbuf[1] = 1 - player;
			wbuf[2] = 0x3;
			NetServer::SendBufferToPlayer(nullptr, STOC_GAME_MSG, wbuf, 3);
			sd->IteratePlayers(NetServer::ReSendToPlayer);
			sd->replay_stream.emplace_back(wbuf, 2);
			sd->match_result.push_back(1 - player);
			sd->DuelEndProc();
		}
	}
}

}
