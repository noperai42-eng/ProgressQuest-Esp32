#pragma once

#include <stdint.h>

typedef enum {
    M8_COMMON = 0,
    M8_RARE = 1,
    M8_LEGENDARY = 2,
    M8_GLITCH = 3,
    M8_SECRET = 4,
    M8_CLASSIC = 5,
    M8_ROAST = 6,
    M8_CARD = 7,
    M8_SKILL = 8,
    M8_RICKROLLED = 9
} M8Rarity;

typedef enum {
    M8_MODE_ORACLE = 0,
    M8_MODE_CLASSIC = 1,
    M8_MODE_ROAST = 2,
    M8_MODE_COUNT = 3
} M8Mode;

typedef enum {
    M8_EGG_HARD = 0,
    M8_EGG_SPAM = 1,
    M8_EGG_NIGHT = 2,
    M8_EGG_COUNT = 3
} M8Egg;

typedef enum {
    M8_LANG_DE = 0,
    M8_LANG_EN = 1
} M8Lang;

typedef struct {
    const char *en;
    const char *de;
    uint8_t rarity;
    uint8_t mode;
    uint8_t tag;
    int8_t dy;
} M8Answer;

static const M8Answer k_m8_answers[] = {
    /* COMMON (Oracle) - Yes */
    {"YES.\nOBVIOUSLY.",        "JA.\nKLAR DOCH.",       M8_COMMON, 0, 0, -10},
    {"ABSOLUTELY.",             "ABSOLUT.",              M8_COMMON, 0, 0, -14},
    {"100%\nCONFIRMED",         "100%\nBESTAETIGT",      M8_COMMON, 0, 0, -10},
    {"THE STARS\nSAY YES",      "DIE STERNE\nSAGEN JA",  M8_COMMON, 0, 0,   0},
    {"GO FOR IT",               "MACH ES!",              M8_COMMON, 0, 0,  -4},
    {"DO IT.\nNO REGRETS.",     "TU ES.\nOHNE REUE.",    M8_COMMON, 0, 0, -12},
    {"BIG YES",                 "GROSSES JA",            M8_COMMON, 0, 0,   2},
    {"YEP.\nTOTALLY.",          "JEP.\nTOTAL.",          M8_COMMON, 0, 0,  -2},
    {"ALL GREEN\nLIGHTS",       "ALLES AUF\nGRUEN",      M8_COMMON, 0, 0,   2},
    {"I SEE IT\nHAPPENING",     "ICH SEH ES\nKOMMEN",    M8_COMMON, 0, 0,  -8},
    {"SURE\nTHING",             "SICHERE\nSACHE",        M8_COMMON, 0, 0,   6},
    {"SAY LESS.\nYES.",         "KLARE SACHE.\nJA.",     M8_COMMON, 0, 0,   4},
    {"CERTIFIED\nYES",          "GEPRUEFTES\nJA",        M8_COMMON, 0, 0,   4},
    {"FULL SEND",               "VOLLGAS!",              M8_COMMON, 0, 0,  -6},
    {"YES. BE\nCOOL ABOUT\nIT", "JA. BLEIB\nLOCKER",     M8_COMMON, 0, 0,  -2},
    /* COMMON (Oracle) - Maybe */
    {"HMM...\nMAYBE?",          "HMM...\nVIELLEICHT?",   M8_COMMON, 0, 0,   2},
    {"ASK AGAIN\nAFTER\nDINNER","FRAG NACH\nDEM ESSEN",  M8_COMMON, 0, 0,   2},
    {"THE FOG IS\nTOO THICK",   "DER NEBEL\nIST DICHT",  M8_COMMON, 0, 0,  -6},
    {"FOCUS. THEN\nSHAKE\nAGAIN","FOKUS! DANN\nSCHUETTELN", M8_COMMON, 0, 0, 4},
    {"TOO EARLY\nTO TELL",      "NOCH ZU\nFRUEH",        M8_COMMON, 0, 0,   0},
    {"SIGNAL WEAK.\nTRY AGAIN", "SCHWACHES\nSIGNAL",     M8_COMMON, 0, 0,  -8},
    {"50/50.\nFLIP A COIN",     "50/50.\nWIRF MUENZE",   M8_COMMON, 0, 0, -10},
    {"ASK ME\nTOMORROW",        "FRAG MICH\nMORGEN",     M8_COMMON, 0, 0,  -8},
    {"STILL\nTHINKING...",      "DENKE\nNOCH NACH...",   M8_COMMON, 0, 0,  -8},
    {"ASK AFTER\nHOMEWORK",     "FRAG NACH\nDER ARBEIT", M8_COMMON, 0, 0,  -8},
    {"DEPENDS ON\nTHE WIFI",    "HAENGT AM\nWLAN",       M8_COMMON, 0, 0,  -2},
    {"REROLL",                  "NEU\nWUERFELN",         M8_COMMON, 0, 0,   4},
    {"THE ORB IS\nCONFUSED",    "DIE KUGEL\nIST VERWIRRT", M8_COMMON, 0, 0, -6},
    {"MAYBE.\nMAYBE NOT.",      "VIELLEICHT.\nODER NICHT.", M8_COMMON, 0, 0, -10},
    {"SLEEP\nON IT",            "SCHLAF\nDRUEBER",       M8_COMMON, 0, 0,   8},
    /* COMMON (Oracle) - No */
    {"NOPE.",                   "NOE.",                  M8_COMMON, 0, 0,   8},
    {"NOT A\nCHANCE",           "KEINE\nCHANCE",         M8_COMMON, 0, 0,   2},
    {"I WOULDN'T\nBET ON IT",   "WUERDE NICHT\nWETTEN",  M8_COMMON, 0, 0,  -4},
    {"THE STARS\nSAY NO",       "DIE STERNE\nSAGEN NEIN",M8_COMMON, 0, 0,   2},
    {"HARD PASS",               "LIEBER\nNICHT",         M8_COMMON, 0, 0,  -6},
    {"NO.\nJUST NO.",           "NEIN.\nEINFACH NEIN.",  M8_COMMON, 0, 0,  -2},
    {"UNLIKELY.\nVERY.",        "SEHR\nUNWAHRSCH.",      M8_COMMON, 0, 0,   4},
    {"NOT\nHAPPENING",          "PASSIERT\nNICHT",       M8_COMMON, 0, 0,  -8},
    {"NO WAY,\nJOSE",           "AUF KEINEN\nFALL",      M8_COMMON, 0, 0,   8},
    {"NEGATIVE",                "NEGATIV",               M8_COMMON, 0, 0,  -2},
    {"NOT TODAY",               "NICHT HEUTE",           M8_COMMON, 0, 0,  -6},
    {"ABSOLUTELY\nNOT",         "ABSOLUT\nNICHT",        M8_COMMON, 0, 0,  -2},
    {"THAT'S A NO\nFROM ME",    "VON MIR\nEIN NEIN",     M8_COMMON, 0, 0,   0},
    {"NOPE.\nNEXT.",            "NOE.\nNAECHSTE.",       M8_COMMON, 0, 0,   8},
    /* RARE (Oracle) */
    {"GG. YOU\nWIN THIS ONE",   "GG. DAS GEHT\nAN DICH", M8_RARE, 0, 0, -14},
    {"CRITICAL\nHIT! YES!",     "KRITISCHER\nTREFFER! JA!", M8_RARE, 0, 0, -2},
    {"PLOT TWIST:\nYES",        "PLOT TWIST:\nJA!",      M8_RARE, 0, 0,  -2},
    {"THE CODE\nCOMPILES.\nYES.","DER CODE\nBAUT. JA!",  M8_RARE, 0, 0,   4},
    {"ASK YOUR\nCAT",           "FRAG DEINE\nKATZE",     M8_RARE, 0, 0,   6},
    {"NOT EVEN IN\nA PARALLEL\nUNIVERSE", "NICHT MAL IM\nMULTIVERSUM", M8_RARE, 0, 0, -6},
    {"MY LAWYER\nSAYS NO\nCOMMENT", "MEIN ANWALT\nSCHWEIGT", M8_RARE, 0, 0, -4},
    {"RESPAWN AND\nTRY AGAIN",  "RESPAWN &\nNOCHMAL",    M8_RARE, 0, 0,  -6},
    {"THAT'S A\nSIDE QUEST",    "DAS IST EINE\nSIDEQUEST", M8_RARE, 0, 0, -8},
    {"THE UNIVERSE\nSHRUGS",    "DAS ALL\nZUCKT ACHSELN", M8_RARE, 0, 0, -8},
    {"BRUH.\nNO.",              "DIGGA.\nNEIN.",         M8_RARE, 0, 0,   8},
    {"ASK DAD.\nSERIOUSLY.",    "FRAG PAPA.\nERNSTHAFT.", M8_RARE, 0, 0, -8},
    {"GIT\nGUD",                "WERD\nBESSER!",         M8_RARE, 0, 0,   8},
    {"NERF THAT\nIDEA",         "NERF DIESE\nIDEE",      M8_RARE, 0, 0,   4},
    {"BUFFERING...",            "LAEDT...",              M8_RARE, 0, 0, -10},
    {"+1000 AURA.\nYES.",       "+1000 AURA.\nJA.",      M8_RARE, 0, 0,   0},
    {"-500 AURA.\nNO.",         "-500 AURA.\nNEIN.",     M8_RARE, 0, 0,   2},
    {"NO CAP.\nYES.",           "OHNE WITZ.\nJA.",       M8_RARE, 0, 0,   8},
    {"LAG SPIKE.\nASK AGAIN",   "LAG SPIKE.\nFRAG NEU",  M8_RARE, 0, 0,  -6},
    {"LOADING\nWISDOM...\n99%", "LADE\nWEISHEIT\n99%",   M8_RARE, 0, 0,   4},
    {"ACHIEVEMENT\nUNLOCKED",   "ERFOLG\nFREIGESCH.",    M8_RARE, 0, 0,  -6},
    {"CHAT, IS\nTHIS REAL?\nYES.","CHAT, ECHT?\nJA!",    M8_RARE, 0, 0,   2},
    /* LEGENDARY (Oracle) */
    {"DESTINY\nSAYS YES",       "SCHICKSAL\nSAGT JA",    M8_LEGENDARY, 0, 0, -2},
    {"THE PROPHECY\nIS TRUE",   "PROPHEZEIUNG\nIST WAHR",M8_LEGENDARY, 0, 0, -8},
    {"IT IS\nWRITTEN",          "ES STEHT\nGESCHRIEBEN", M8_LEGENDARY, 0, 0, -2},
    {"MAIN\nCHARACTER\nENERGY", "HAUPTFIGUR\nENERGIE!",  M8_LEGENDARY, 0, 0,  0},
    {"UNSTOPPABLE.",            "UNAUFHALTBAR",          M8_LEGENDARY, 0, 0, -14},
    {"LEGENDS\nNEVER LOSE",     "LEGENDEN\nSIEGEN IMMER",M8_LEGENDARY, 0, 0, -10},
    {"+9999\nAURA",             "+9999\nAURA",           M8_LEGENDARY, 0, 0,  8},
    {"GOD TIER\nYES",           "GOETTLICHES\nJA!",      M8_LEGENDARY, 0, 0,  6},
    {"CRITICAL\nSUCCESS",       "KRITISCHER\nERFOLG!",   M8_LEGENDARY, 0, 0, -2},
    {"THE STARS\nALIGNED.\nYES.","STERNE STEHN\nPERFEKT!", M8_LEGENDARY, 0, 0, 6},
    {"DENIED BY\nTHE COSMOS",   "VOM KOSMOS\nABGELEHNT", M8_LEGENDARY, 0, 0, -10},
    {"FATE SAYS\nABSOLUTELY\nNOT","SCHICKSAL\nSAGT NEIN!", M8_LEGENDARY, 0, 0, -4},
    /* GLITCH (Oracle) */
    {"ERROR 404:\nFUTURE NOT\nFOUND", "ERROR 404:\nZUKUNFT WEG", M8_GLITCH, 0, 0, -2},
    {"SYSTEM\nOVERLOAD.\nASK LATER", "SYSTEM\nUEBERLASTET", M8_GLITCH, 0, 0, -6},
    {"DIVIDE BY\nZERO.\nREBOOTING", "TEILE DURCH\nNULL. REBOOT", M8_GLITCH, 0, 0, -8},
    {"BLUE SCREEN\nOF DESTINY", "BLUESCREEN\nDES ORAKELS", M8_GLITCH, 0, 0, -8},
    {"NULL\nPOINTER.\nSORRY.",  "NULL-\nZEIGER.\nSORRY.", M8_GLITCH, 0, 0,  4},
    {"SEGFAULT.\nASK\nAGAIN",   "SEGFAULT.\nFRAG NEU",   M8_GLITCH, 0, 0,  6},
    /* SECRET Easter Eggs (Oracle) */
    {"WHOA!\nEASY THERE",       "WHOA!\nGANZ RUHIG!",    M8_SECRET, 0, M8_EGG_HARD, -10},
    {"I'M DIZZY.\nASK NICELY",  "MIR IST\nSCHWINDELIG!", M8_SECRET, 0, M8_EGG_HARD, -8},
    {"I'M MAGIC,\nNOT A\nMARACA","BIN MAGISCH,\nKEIN SHAKER", M8_SECRET, 0, M8_EGG_HARD, 0},
    {"STOP! YOU\nSCRAMBLED\nTHE FUTURE", "STOPP! ALLES\nDURCHMIXED!", M8_SECRET, 0, M8_EGG_HARD, -10},
    {"PATIENCE,\nYOUNG ONE",    "GEDULD,\nJUNGER HELD",  M8_SECRET, 0, M8_EGG_SPAM, -8},
    {"SAME\nQUESTION\nAGAIN?",  "SCHON WIEDER\nDIESELBE?", M8_SECRET, 0, M8_EGG_SPAM, 4},
    {"ASKING\nAGAIN WON'T\nHELP","OFT FRAGEN\nHILFT NICHT", M8_SECRET, 0, M8_EGG_SPAM, -4},
    {"GO TO\nSLEEP.",           "GEH JETZT\nSCHLAFEN.",  M8_SECRET, 0, M8_EGG_NIGHT, 4},
    {"THE ORB\nIS ASLEEP.\nYOU TOO.","DIE KUGEL\nSCHLAEFT!", M8_SECRET, 0, M8_EGG_NIGHT, -2},
    /* CLASSIC (20 Original Magic 8-Ball Antworten) */
    {"IT IS\nCERTAIN",          "ES IST\nSICHER",        M8_CLASSIC, 1, 0,  0},
    {"IT IS\nDECIDEDLY\nSO",    "ES IST\nENTSCHIEDEN",   M8_CLASSIC, 1, 0,  2},
    {"WITHOUT A\nDOUBT",        "OHNE JEDEN\nZWEIFEL",   M8_CLASSIC, 1, 0,  2},
    {"YES,\nDEFINITELY",        "JA,\nDEFINITIV",        M8_CLASSIC, 1, 0, -8},
    {"YOU MAY\nRELY ON IT",     "VERLASS DICH\nDRAUF",   M8_CLASSIC, 1, 0, -6},
    {"AS I SEE IT,\nYES",       "SO WIE ICH\nES SEHE: JA", M8_CLASSIC, 1, 0, 2},
    {"MOST\nLIKELY",            "SEHR\nWAHRSCHEINL.",    M8_CLASSIC, 1, 0,  4},
    {"OUTLOOK\nGOOD",           "AUSSICHTEN\nGUT",       M8_CLASSIC, 1, 0,  6},
    {"YES",                     "JA",                    M8_CLASSIC, 1, 0,  8},
    {"SIGNS POINT\nTO YES",     "ZEICHEN\nAUF JA",       M8_CLASSIC, 1, 0, -2},
    {"REPLY HAZY,\nTRY AGAIN",  "ANTWORT VAGE,\nFRAG NEU", M8_CLASSIC, 1, 0, -6},
    {"ASK AGAIN\nLATER",        "FRAG SPAETER\nNOCHMAL", M8_CLASSIC, 1, 0,  4},
    {"BETTER NOT\nTELL YOU\nNOW","SAG ICH DIR\nNOCH NICHT", M8_CLASSIC, 1, 0, 6},
    {"CANNOT\nPREDICT\nNOW",    "KANN ES NICHT\nSEHEN",  M8_CLASSIC, 1, 0,  8},
    {"CONCENTRATE\nAND ASK\nAGAIN","KONZENTRIER\nDICH & FRAG", M8_CLASSIC, 1, 0, 2},
    {"DON'T\nCOUNT ON IT",      "RECHNE NICHT\nDAMIT",   M8_CLASSIC, 1, 0, -10},
    {"MY REPLY\nIS NO",         "MEINE ANTWORT\nIST NEIN", M8_CLASSIC, 1, 0, 6},
    {"MY SOURCES\nSAY NO",      "MEINE QUELLEN\nSAGEN NEIN", M8_CLASSIC, 1, 0, -2},
    {"OUTLOOK\nNOT SO\nGOOD",   "AUSSICHTEN\nSCHLECHT",  M8_CLASSIC, 1, 0,  8},
    {"VERY\nDOUBTFUL",          "SEHR\nZWEIFELHAFT",     M8_CLASSIC, 1, 0, -6},
    /* ROAST */
    {"YES. EVEN\nYOU CAN'T\nBLOW IT", "JA. SELBST\nDU PACKST ES", M8_ROAST, 2, 0, 0},
    {"NO. AND\nDEEP DOWN\nYOU KNEW", "NEIN. DU\nWUSSTEST ES", M8_ROAST, 2, 0, -6},
    {"THAT\nQUESTION\nWAS MID", "DIE FRAGE\nWAR MITTEL", M8_ROAST, 2, 0,  0},
    {"YES, BUT\nONLY BY\nACCIDENT", "JA, ABER NUR\nAUS ZUFALL", M8_ROAST, 2, 0, -4},
    {"BRO REALLY\nASKED A\nBALL", "DU FRAGST\nECHT NE KUGEL", M8_ROAST, 2, 0, 8},
    {"ERROR:\nQUESTION\nTOO EASY", "FEHLER:\nFRAGE ZU LEICHT", M8_ROAST, 2, 0, -4},
    {"YES. I'M\nAS SHOCKED\nAS YOU", "JA. BIN SELBST\nGESCHOCKT", M8_ROAST, 2, 0, -2},
    {"LOL. NO.",                "LOL. NEIN.",            M8_ROAST, 2, 0,  2},
    {"TOUCH\nGRASS, THEN\nASK", "GEH MAL RAUS\nDANN FRAG", M8_ROAST, 2, 0, -4},
    {"NOPE. GO\nDO YOUR\nHOMEWORK", "NOE. MACH\nDEINE PFLICHT", M8_ROAST, 2, 0, -8},
    {"MAYBE IF\nYOU TRIED\nHARDER", "WENN DU DICH\nMEHR MUEHST", M8_ROAST, 2, 0, 2},
    {"THAT'S A\nNO, CHAMP",     "EIN NEIN,\nCHAMPION",   M8_ROAST, 2, 0, -6},
    {"YOUR ASK\nGAVE ME A\nHEADACHE", "DEINE FRAGE\nMACHT KOPFWEH", M8_ROAST, 2, 0, -6},
    {"SURE, AND\nI'M A\nPINEAPPLE", "KLAR, UND ICH\nBIN ANANAS", M8_ROAST, 2, 0, -8},
    {"BIG IF\nTRUE. IT\nISN'T.", "KRASS WENN.\nISSES NICHT.", M8_ROAST, 2, 0, 6},
    {"IN YOUR\nDREAMS",         "IN DEINEN\nTRAEUMEN",   M8_ROAST, 2, 0,  2},
    {"YES. STAY\nHUMBLE",       "JA. BLEIB\nBESCHEIDEN", M8_ROAST, 2, 0,  2},
    {"NAH. NICE\nTRY THOUGH",   "NEE. NETTER\nVERSUCH",  M8_ROAST, 2, 0, -10},
    {"ASK DAD.\nI'M OFF\nDUTY", "FRAG PAPA.\nHAB PAUSE", M8_ROAST, 2, 0,  8},
    {"NOT WITH\nTHAT\nATTITUDE","NICHT MIT\nDER LAUNE",  M8_ROAST, 2, 0, -4},
    {"THE VIBES\nSAY NO",       "DIE VIBES\nSAGEN NEIN", M8_ROAST, 2, 0,  4},
    {"NO. BUT\nNICE HAIR\nTODAY","NEIN. ABER\nGUTE FRISUR", M8_ROAST, 2, 0, 6},
    {"-100 AURA\nFOR ASKING",   "-100 AURA\nFUERS FRAGEN", M8_ROAST, 2, 0, -8},
    {"THAT'S\nNOT IT,\nCHIEF",  "DAS WAR\nNIX, CHEF",    M8_ROAST, 2, 0,  6},
    {"YES. WRITE\nIT DOWN,\nGENIUS", "JA. SCHREIB\nES AUF, GENIE", M8_ROAST, 2, 0, 2},
    {"OBVIOUSLY.\nNEXT\nQUESTION", "KLAR DOCH.\nNAECHSTE!", M8_ROAST, 2, 0, -4},
    {"ASK WHEN\nYOUR ROOM\nIS CLEAN", "ERST WENN\nAUFGERAEUMT", M8_ROAST, 2, 0, -2},
    {"WOW. EVEN\nTHE BALL\nIS TIRED", "WOW. SELBST\nICH BIN MUEDE", M8_ROAST, 2, 0, 0},
    {"YES. NOW\nGO BRAG",       "JA. JETZT\nGIB AN",     M8_ROAST, 2, 0,  0},
    {"PLOT\nTWIST: NO",         "PLOT TWIST:\nNEIN",     M8_ROAST, 2, 0, -6},
    {"ASKED AND\nIGNORED",      "GEFRAGT &\nIGNORIERT",  M8_ROAST, 2, 0,  0},
    {"FINE. YES.\nHAPPY NOW?",  "NA GUT. JA.\nZUFRIEDEN?", M8_ROAST, 2, 0, -10},
    {"YES. DON'T\nMAKE IT\nWEIRD", "JA. MACH ES\nNICHT KOMISCH", M8_ROAST, 2, 0, 6},
    {"YES. TELL\nNO ONE I\nHELPED", "JA. SAG KEINEM\nICH HALF", M8_ROAST, 2, 0, 2},
    /* SECRET Easter Eggs (Roast) */
    {"SHAKING ME\nWON'T\nHELP YOU", "SCHUETTELN\nHILFT DIR NIX", M8_SECRET, 2, M8_EGG_HARD, -4},
    {"RELAX,\nDRAMA\nLLAMA",    "ENTSPANN\nDICH MAL!",   M8_SECRET, 2, M8_EGG_HARD, 4},
    {"SAME\nQUESTION.\nSAME NO.", "GLEICHE FRAGE\nGLEICHES NEIN", M8_SECRET, 2, M8_EGG_SPAM, -2},
    {"NO. ALSO\nGO TO BED.",    "NEIN. UND\nAB INS BETT.", M8_SECRET, 2, M8_EGG_NIGHT, -6},
    /* MODE CARDS & SPECIALS */
    {"ORACLE\nMODE",            "ORAKEL\nMODUS",         M8_CARD, 0, M8_MODE_ORACLE,  6},
    {"CLASSIC\nMODE",           "KLASSIK\nMODUS",        M8_CARD, 1, M8_MODE_CLASSIC, 6},
    {"ROAST\nMODE",             "ROAST\nMODUS",          M8_CARD, 2, M8_MODE_ROAST,   6},
    {"SKILL\nISSUE",            "UEBUNG\nFEHLT!",        M8_SKILL, 0, 0, 6},
    {"YOU GOT\nRICKROLLED",     "DU WURDEST\nGERICKROLLT", M8_RICKROLLED, 2, 0, -8},
};

#define M8_ANSWER_COUNT ((int)(sizeof(k_m8_answers) / sizeof(k_m8_answers[0])))
