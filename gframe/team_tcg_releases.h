#ifndef TEAM_TCG_RELEASES_H
#define TEAM_TCG_RELEASES_H

#include <algorithm>
#include <cstdint>
#include <iterator>

// Team play build: cards already released in the TCG that Project Ignis' databases still list as
// OCG-only or as pre-releases. From the official English lists of Beyond the Brave (BETB) and
// Glorious Victors (GLVI), matched by card number. An entry has no effect once the databases
// themselves mark the card as TCG, so old entries can stay until someone tidies up.

namespace ygo {

// Sorted by card number
inline constexpr uint32_t TEAM_TCG_RELEASES[] = {
	1280391, // Advent of Atlantis
	1710647, // Yoa the Plague Ashtra
	2606417, // Reversal Box
	2729965, // Hey, Space Trunade!
	2906939, // Ashtrashen - Gate to the Worlds Beyond
	2932235, // Thousand Umbral Horror
	3064783, // Shining Umbral Horror
	3129527, // Sleepy Scapegoats
	3441553, // Sacred Beasts Skyfall
	3841104, // Stratiae the Stratasmasher Dino
	4063756, // Mediclius the Extraordinary Power Patron
	4663194, // Dark City at Midnight
	4881365, // Alligator's Dragon Knight
	7428507, // Trirealm Rift Gorging Gorge
	8540055, // Trirealm Rift Blizzards
	9362643, // The Bright Lights of Raise Moon
	9484285, // Squeeze, the Full Moon of Raise Moon - JACKPOT!
	9762295, // Return Journey to the Light "Zenet"
	10007434, // Zenet Revelator Amenhotep
	10611873, // Kulshe, the Beacon of Raise Moon
	10884847, // Zenet-Mose Nekhbet
	11333460, // Carol, the Elegance of Raise Moon
	12555008, // Zenet Cataract
	15185344, // Crowned Siclavee
	16908882, // Number 104: Masquerade V
	17020474, // Ashtraja Susanoo
	17242022, // Red-Eyes Black Dragon Exceed
	17242023, // Red-Eyes Black Dragon Exceed
	19491080, // Clown Crew Cappello
	22623509, // Verre, the Maid of Endymion
	24203749, // The Great Gallant Bandit
	24203750, // The Great Gallant Bandit
	24925387, // Adamancipator Conductor
	25158975, // Destiny HERO - Destro-Dogma
	26116996, // Revenge of the Paper Dolls
	28968609, // Garbage Golem
	29081251, // Hubrow, Founder of the Ominous Observers
	30068809, // Adamancipator Mates
	30945251, // Blitzclique Overvolt
	33700664, // Trirealm Rift Vilvortex
	33822112, // Trirealm Rift Savage Storms
	34645790, // Trirealm Rift Blaze
	35761342, // Trirealm Rift Hollows
	36270527, // Ars Magna the Finite and the Infinite
	37092104, // Monster Arms of Atlantis
	37279096, // Ars Magna "Citrinitas"
	37839434, // Ashtra's Domain
	38001022, // Barian's Seal
	38114652, // Mikumari the Banisher Ashtra
	38331244, // Akasuna the Battle Ashtra
	38391684, // Atlantis, City of the Sea Dragon
	39053882, // V Umbral Horror
	39123673, // Spell Power Attainment
	39513225, // Barian's Seventh Untopia
	40235813, // Dark Time Wizard
	40275470, // Jinzo - Energy Shocker
	41458361, // Adamancipator Luminous
	41570943, // Azure Ocean Dragon Lord - Neo-Daedalus Rage
	42396591, // Number C104: Umbral Horror Masquerade Victory
	43419178, // Ashtraya Mikumari-no-Mikoto
	45151304, // Amduat Zenet
	46273941, // Pere-Zenet Em Heru
	46983930, // Stars of Raise Moon
	47095439, // Zenet-Nakhte Sphinx
	47605577, // Squeeze, the New Moon of Raise Moon
	47828069, // Lapi, the Wings of Raise Moon
	48940617, // Zenet Thunder Fall
	50208444, // Elemental Saga Doriado
	50208445, // Elemental Saga Doriado
	51420096, // Adamancipator Crystal - Tiamite
	54641720, // Destiny HERO - Dreadnought Master
	55363218, // Cartoon Shade
	55585856, // Ms. Tick Call
	60811211, // Trirealm Rift Darkness
	61033809, // Trirealm Rift Havocs
	62368221, // Ars Magna the Corruption and the Purification
	62542673, // Destiny HERO - Doom Overlord
	63111591, // Crow, the Carrion Cutpurse
	63481713, // Siren Vortex of Atlantis
	64233143, // Daedalus Maelstrom
	64455720, // Ashtra's Web
	64603351, // Levia-Dragon of Atlantis - Daedalus
	65118318, // Foolish Graverobber
	65195679, // Trirealm Rift Verdict
	65325949, // Kuzuha the Hex Ashtra
	65785782, // Call of Atlantis
	71155456, // Trirealm Rift Heavens
	72278590, // Zenet Per Aarkh
	72978038, // Raise Moon - The City that Never Sleeps
	73090586, // Cielo, the Night Sky of Raise Moon - No More Bets!
	73490148, // Tau-Zenet Adjat
	74212164, // Sharna, the Blade of Raise Moon
	75518330, // Barian's Hope
	75934716, // Cielo, the Veil of Raise Moon
	76334960, // Invocation - "Grail"
	76548531, // Gorgonic Umbral Horror
	76630812, // Graceful & Skull Dice
	76660178, // Fisherman of Legend
	77456448, // Spell Shattering Sword
	77482666, // Swiftwind Panther Warrior
	77856460, // Helping Robo for Underwater Combat
	78579058, // Levia-Dragoon - Daedalus
	79791695, // CXyz Hope Chaos Barian Dragon
	79791696, // CXyz Hope Chaos Barian Dragon
	80635735, // Invoked De Anima
	81758313, // Myriaday Dragon
	82370493, // Predaplant Daredevil
	82692552, // Coralianectes, the Luminous Cradle Dragon
	82970905, // Father Grizzly
	84512726, // Zenet Revelator Nefertari
	89913287, // Adamancipator Risen - Tiamite
	90098000, // Warchief of Atlantis
	90728287, // Ars Magna "Philosophorum"
	90875418, // Theorealized Medius
	91444835, // Ashtra's Howl
	92447211, // Long-Tailed Black Horse
	96205925, // Trirealm Rift Delectation
	97818130, // Black Skull Dragon, the Archfiend of Unity
	98931282, // Destiny HERO - Dreadnought Servant
	99505609, // Bingo!
	99753860, // Ars Magna the Division and the Union
	101402082, // Tigress in Silent Repose
	101402083, // Just Flip a Coin
	101402084, // Kumenyo, the Nine-Hued Deer
	101402085, // Kerolia the Frolicsome
	101402086, // Archidux, the Squid Sorcerer
	101402087, // Skyborne Blue Cularsaw
	101402088, // Half Slice of Nickeline
	101402089, // Chaospawn Bishop
	101402090, // Angelechy Castellan
	101402091, // Angelechy Seneschal
	101402092, // Angelechy Strategy Score
	101402093, // Angelechy Brilliant Move
	101402094, // Angelechy Opposition
	101402095, // Angelechy Endgame Problem
	101402096, // Angelechy Verdict
	101402101, // Audhumla, Progenitor of the Frozen Expanse
};

inline bool IsTeamTcgRelease(uint32_t code) {
	return std::binary_search(std::begin(TEAM_TCG_RELEASES), std::end(TEAM_TCG_RELEASES), code);
}

}

#endif //TEAM_TCG_RELEASES_H
