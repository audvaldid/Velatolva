# Heimildir V18 · VAG DPF/rail/EGR

Nákvæm vélartölva úr lestri bílsins: 03L906018JC, hugbúnaður 9978, ASAM EV_ECM20TDI01103L906018JC, gagnalýsingarútgáfa 003004.

Engin opin nákvæm ODX-/gagnalýsing fyrir þessa samsetningu fannst við leit. Leitað var að hlutarnúmeri, hugbúnaði og ASAM-heiti og skoðuð opin PQ35-verkefni. Því er ekkert nýtt VAG-gildi merkt eðlisfræðilega staðfest fyrir bílinn. Svar eða vænt gagnalengd eitt og sér staðfestir ekki merkingu. EGR-raunstaða fannst ekki. Þessi útgáfa býður ekki falskt stöðuskynjaragildi eða sjálfvirkt DPF-já/nei.

Heimildir:

- [OBDb Audi-Q3](https://github.com/OBDb/Audi-Q3/blob/main/signalsets/v3/default.json): PQ35 rail 1169/116A, EGR-stýring 10C2, DPF 115C/114E/114F/1156/115E/10FB/11B2/10F9/14F5. Sumir reitir hafa unknown-einingu eða prófunarsíur sem staðfesta ekki 2012. Einkum er 115E-skölun ósamræmanleg öðrum verkefnum; aðeins hrá 32 bita heiltala birtist. Rail-eining erunknown í heimild og því ekki settbar á VAG-gildin.
- [yangosoft/dpf](https://github.com/yangosoft/dpf/blob/master/src/dpf.cpp): höfundi tókst lestur á CAGA-vél, ekki bílnum okkar. Skoðar114F/1156/115B.115B er aðeins hrátt stöðubæti í okkar útgáfu; stöðubitar eru ekki túlkaðir.
- [DPF Load Monitor Wide](https://github.com/v-cu/dpf-load-monitor-wide/blob/main/firmware/main/can_dpf.c): sambærileg DPF-/hitagildi. Við tökum ekki hraðann 35 ms, þrengingu eða clamping úr verkefninu. Heimildirnar eru ekki nákvæm lýsing JC/9978.
- [OBDb Skoda-Superb](https://github.com/OBDb/Skoda-Superb/blob/main/signalsets/v3/default.json): command-listi tómur þegar skoðað var.

OBDb-heimildir eru CC BY-SA 4.0. Athugasemd verkefnisins biður framleiðendur að hafa samband áður en vara er sett á markað. Hér er um persónulegt námsverkefni að ræða. V-cu-verkefnið erCC BY-NC-SA 4.0; nýi kóðinn er sjálfstæður og notar aðeins birt greiningarauðkenni til samanburðar.

Sóttar textaheimildir eru varðveittar í work/v18-research; enginn fastbúnaður bíls var sóttur eða breytt.

## Skráðar útgáfur sóttra textaheimilda

- audi-q3-default.json: SHA256 b4f52afb9fc088dfa53dc2c79230a1e66d964b4a2df45921ff13eb77d88bdc9b
- can_dpf.c: SHA256 843ff5e65fbb4e71dc3b5d853f5e1ebccdd5840170f9e6de928d15f9ad5636fb
- can_dpf.h: SHA256 21781bfd236a2c2813943b8068cf149add5be74190e1a86e00e2af75b9f1d8c9

## VCDS-uppsetning notanda

Við skoðun C:/Ross-Tech/VCDS fannst UDS_EV/EV_ECM20TDI01103L906018JC.rod (2.019 bæti) og Labels/03L-906-018-CFF.clb (1.788 bæti). ROD-skráarheitið samsvarar ASAM-fjölskyldunni úr bílnum. Heitið eitt staðfestir ekki útgáfu 9978 eða einingar einstakra DID. Báðar skrár eru ekki textaskrár og innihaldið var ekki afkóðað. CLB er dulkóðað snið samkvæmt Ross-Tech. Engin markvélartölvutilvísun fannst í leit í venjulegum LBL-/TXT-/CFG-skrám; Logs og Scans innihéldu aðeins ReadMe.

Þetta er staðfesting á tilvist VCDS-gagnaskráa, ekki ný staðfesting á greiningarauðkennum, skölun eða einingum. Eðlileg útflutningur mæligilda úr VCDS gæti hjálpað við samanburð; UDS-mæligildakort í VCDS krefst HEX-V2 eða HEX-NET og samsvarandi ROD-skrár samkvæmt [Ross-Tech](https://www.register.ross-tech.com/vcds/tour/controller-channels-map.php).
