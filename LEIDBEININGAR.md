# V18 · VAG-mæligildi til prófunar

Nýi hnappurinn Byrja VAG-mælingu les DPF-/rail-/EGR-auðkenni sem þarf að sannreyna á bílnum. Nákvæm gagnalýsing JC/9978 fannst ekki. Sjá HEIMILDIR.md. Fyrri sameinaði lesturinn er áfram tiltækur óbreyttur.

1. Bíll kyrrstæður íP, utandyra ef vélin gengur. Tengdu búnaðinn og svissaðu á.
2. Í VAG-panelnum: Auðkenna vélartölvu. Krafist er nýlegrar nákvæmrar JC/9978/ASAM003004-auðkenningar í bæði skjá og ESP.
3. Innan tveggja mínútna: Byrja VAG-mælingu. Fyrst eru lesnar nýjar OBD-stuðningsgrímur, síðan 13 föst DID einu sinni.
4. Vænt jákvæð svör fara í samfelldan lestur. NRC 31 og NRC 22 eða svarleysi í könnun eru skráð og viðkomandi auðkenni ekki prófað aftur í sömu lotu. Þrjú svarleysi í röð stöðva könnun. Óvænt margra ramma svör, aðgangshöfnun eða ósamræmi stöðva lestur.
5. Lestur heldur áfram þar til Stöðva VAG-mælingu er valið. Samskipta-, sendingar- eða USB-villa og glataður heartbeat stöðva lesturinn. Engin sjálfvirk endursending eða endurræsing.
6. Vista VAG-mæligildi ·CSV og Vista mælingaskrá. CSV inniheldur raunverulegar niðurstöður með hráum bætum, NRC, tíma, túlkunarstöðu og einkennamerkingum.

## Túlkun

Allar nýjar VAG-túlkanir eru tilgátur. Hrá1169/116A-gildi hafa enga staðfesta bar-einingu. Prófreikningur, þar sem birtur, er skýrt merktur óstaðfestur og einingar eru ekki færðar yfir á hrátt gildi.10C2 er tilgáta um stýringu; það er ekki merkt sem raunveruleg EGR-lokustaða.115B/115C eru ekki túlkuð sem hreinsun virk/óvirk. Unknown eining og skölun 115E eru ekki fyllt inn með ágiskun.

Samanburðargildi úr almennri OBD-afkóðun: snúningur, hraði, inngjafarpedaliD, mældur railþrýstingur 23, EGR-beiðni 2C og EGR-frávik 2D. Þau eru aðeins lesin ef ný stuðningsgríma leyfir.

## Hraði

Að lágmarki 250 ms milli nýrra beiðna. Allt að 12 beiðnir í hring, um 3 s við skjót svör. Rail-pör, EGR-stýring og hrá DPF-staða fá forgang. Önnur átta VAG-gildi snúast í hægari reit, að hámarki um 24 s þegar öll eru studd. Engin gildi eru mæld samtímis.

## Merking einkenna

Að sögn notanda er reykur viðvarandi og mikill. Reykmerking þýðir sérstaklega áberandi reyk; ómerkt tímabil er ekki reyklaust. Merkingar eru athuganir notanda með áætluðum tíma, ekki reykskynjari eða titringsskynjari.

## Afmörkun

Nýja skipunin b krefst nákvæms auðkennis áður en driver er ræstur. Hún sendir aðeins fasta01-/22-lestra. Engin DPF-hreinsun er ræst, engar stillingar eða kóðar eru skrifuð og engin security/session-breyting er gerð. STBY er sett hátt áður en CAN-rekill er tekinn niður.

Allt að20.000 niðurstöður/mæligildi og2.000 merkingar varðveitt. Vistaðu reglulega.

## Staðfest upphleðsla

V18 var hlaðið á ESP32 Dev Module / COM9. Skráð 332400 bæti (192842 þjöppuð), hash staðfest og RTS-endurræsing. Öll 100 JavaScript-prófin og 64 C++-próf á ESP stóðust. C++-prófið notaði hermdan CAN-rekil; raunverulegur CAN-rekill var ekki ræstur.

Endanlegt V18-handaband við Edge var staðfest: STANDBY, STBY=1, driver=false, canTransmit=false, requestCount=0 og received=0. Nýja VAG-lotan hefur ekki enn verið prófuð á bílnum. Greiningarauðkenni, einingar, skölun og DPF-stöðubitar eru áfram óstaðfest fyrir JC/9978.
