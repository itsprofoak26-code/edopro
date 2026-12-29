#ifndef MATERIALS_H
#define MATERIALS_H

#include <S3DVertex.h>
#include <SMaterial.h>
#include <array>

namespace ygo {

class Materials {
public:
	Materials();
	void GenArrow(float y);
	// The board's centre
	static constexpr float BOARD_X = 3.95f;
	static constexpr int MAX_SIDES = 4;
	void SetActiveVertices(int three_columns, int not_separate_pzones, int team_count = 2);

	using QuadVertex = irr::video::S3DVertex[4];

	QuadVertex vCardFront;
	QuadVertex vCardOutline;
	QuadVertex vCardOutliner;
	QuadVertex vCardBack;
	QuadVertex vSymbol;
	QuadVertex vNegate;
	QuadVertex vTeamLock;
	QuadVertex vChainNum;
	QuadVertex vActivate;
	QuadVertex vField;
	QuadVertex vFieldSpell[2];
	QuadVertex vFieldSpell1[2];
	QuadVertex vFieldSpell2[2];
	QuadVertex vFieldMzone[MAX_SIDES][7];
	// Three or four teams: each side's half of the two Extra Monster Zones it shares with its neighbours
	QuadVertex vMultiEmz[MAX_SIDES][2];
	const auto& getSzone() const { return *vActiveSzone; }
	const auto& getDeck() const { return *vActiveDeck; }
	const auto& getExtra() const { return *vActiveExtra; }
	const auto& getGrave() const { return *vActiveGrave; }
	const auto& getRemove() const { return *vActiveRemove; }
	const auto& getSkill() const { return *vActiveSkill; }
	const auto& getContiAct() const { return *vActiveContiAct; }
	irr::video::S3DVertex vArrow[40];
	irr::video::SColor c2d[4];
	irr::u16 iRectangle[6];
	irr::u16 iArrow[40];
	irr::video::SMaterial mCard;
	irr::video::SMaterial mTexture;
	irr::video::SMaterial mBackLine;
	irr::video::SMaterial mOutLine;
	irr::video::SMaterial mSelField;
	irr::video::SMaterial mLinkedField;
	irr::video::SMaterial mMutualLinkedField;
	irr::video::SMaterial mTRTexture;
	irr::video::SMaterial mATK;
private:
	void GenerateMultiBoard(int team_count);
	irr::core::vector3df vFieldContiAct[3][4];
	irr::core::vector3df (*vActiveContiAct)[4];
	QuadVertex vPairMzone[2][7];
	std::array<std::array<std::array<std::array<QuadVertex, 8>, MAX_SIDES>, 2>, 2> vFieldSzone;
	std::array<std::array<QuadVertex, 8>, MAX_SIDES>* vActiveSzone;
	std::array<QuadVertex, MAX_SIDES> vFieldDeck[2];
	std::array<QuadVertex, MAX_SIDES>* vActiveDeck;
	std::array<QuadVertex, MAX_SIDES> vFieldExtra[2];
	std::array<QuadVertex, MAX_SIDES>* vActiveExtra;
	std::array<std::array<std::array<QuadVertex, MAX_SIDES>, 2>, 2> vFieldGrave;
	std::array<QuadVertex, MAX_SIDES>* vActiveGrave;
	std::array<std::array<std::array<QuadVertex, MAX_SIDES>, 2>, 2> vFieldRemove;
	std::array<QuadVertex, MAX_SIDES>* vActiveRemove;
	std::array<std::array<std::array<QuadVertex, MAX_SIDES>, 2>, 2> vSkillZone;
	std::array<QuadVertex, MAX_SIDES>* vActiveSkill;
	std::array<std::array<QuadVertex, 8>, MAX_SIDES> vMultiSzone;
	std::array<QuadVertex, MAX_SIDES> vMultiDeck, vMultiExtra, vMultiGrave, vMultiRemove, vMultiSkill;
};

extern Materials matManager;

}

#endif //MATERIALS_H
