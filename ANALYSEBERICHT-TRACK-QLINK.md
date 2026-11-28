# Vitaleon – Analysebericht: Track-Q-Links vs. Force-Screen-Knöpfe

**Stand:** 28. November 2026  
**Projekt:** Vitaleon, VST2-Plugin für Akai Force / MPC (C++ / MPC-SDK)  
**Branch:** `feature/filter-routing` (uncommitted)  
**Plugin-Version:** 0.3.34  
**Zuletzt deployter Stand:** `arm32 da41db19fd6e358e761483cdc52a05fd`  
**Ziel dieses Berichts:** Eine andere KI soll den Fehler analysieren, ohne Zugriff auf das Repo oder die Force zu haben. Der Bericht enthält deshalb Symptome, Architektur, relevante Code-Pfade, alle bisherigen Fixversuche, gesicherte Fakten und offene Hypothesen.

---

## 1. Kurzfassung

Auf der Akai Force sollen die **Track-Modus-Q-Links** die sichtbaren TUI-Knöpfe mitbewegen. Im **Screen-Modus** funktioniert das historisch. Im **Track-Modus** gibt es weiterhin Fehler:

- **Filter 1 Cutoff** (Track-Q-Link, FILTER-1-Ansicht): Der Q-Link lässt sich nicht wirksam drehen; der Wert bleibt um 0 und „springt“.
- **Macro 1** (Track-Q-Link, FILTER-1-Ansicht): Funktioniert zunächst, springt aber nach dem Anschlagen einer Note sofort auf 0, sobald man den Q-Link dreht.
- **Filter 2 Cutoff**: Gleiches Verhalten wie Macro 1.
- Nach einem früheren Fixversuch reagierten **alle** Track-Q-Links nicht mehr; dieser globale Regress wurde zurückgenommen.
- Der aktuelle Stand `da41db…` hat die Group-Ziel-Berechnung entschärft, aber der Nutzer meldet: **„unverändert“**.

Die zentrale offene Frage ist: **Welchen Parameter schreibt die Force im Track-Modus tatsächlich, wenn ein Q-Link gedreht wird?** Davon hängt ab, ob der Fehler im Engine-Parameter, im Group-Slot, in der Q-Link-Zuordnung oder im Host-Refresh liegt. Ein Geräte-Trace existiert noch nicht.

---

## 2. Symptome und Verlauf

### 2.1 Aktueller Nutzerbericht (wörtlich)

> „in der filter 1 ansicht,  
> macro track qlink funktioniert bis ich eine taste anschlage dann springt der wert sofort auf 0  
> wenn ich den qlink macro1 drehe.  
> selbes mikt filter2cutoff,  
>  
> filter1cutoff qlinkj hat weiterhin keien fuinktin bzw kaputt und laesst sich nicht dreghen, der wert belibt um 0 sriungt aber , daher kam meine vorherige anname feedback“

Daraus abgeleitet:

1. In der **FILTER-1-Ansicht** verhält sich der Macro-1-Track-Q-Link zunächst korrekt.
2. Sobald eine **Note** angeschlagen wird, springt der Wert beim Drehen des Macro-1-Q-Links auf **0**.
3. **Filter 2 Cutoff** zeigt dasselbe Verhalten.
4. **Filter 1 Cutoff** lässt sich gar nicht wirksam drehen; der Wert bleibt bei 0 und zuckt lediglich.
5. Der Nutzer vermutet eine **Rückkopplung** („feedback“) zwischen GUI-Knopf und Q-Link.

### 2.2 Frühere Berichte

- „Track q link, filter cutoff auf filter tab immer noch kaputt, der GUI-Knopf springt weiterhin auf 0.“
- „Das funktioniert im Q-Link **Screen**-Modus, im **Track**-Modus nicht.“
- Nach einem Zwischenstand: „jetzt funktioniert gar kein Knopf mehr im Q-Link-Track-Modus, auch nicht die anderen, die gerade nicht angezeigt werden.“
- Danach: Macro 1 und Filter 2 Cutoff funktionieren bis zum Note-On; Filter 1 Cutoff bleibt tot.
- Nach dem letzten Deploy `da41db…`: **„unverändert“**.

### 2.3 Versuchschronologie

| Versuch | Änderung | Deploy | Ergebnis beim Nutzer |
|---|---|---|---|
| A | Group-Slot-Schreibpfad verwendet `slotDisplayTarget`; Regressionstest | früherer Stand | Filter 1 Cutoff weiterhin 0 |
| B | Direct-Engine-Spiegelung sucht Screen-Slots in allen Gruppen; Stale-Page-Test | `28afe8211b50acc70b387d8752e84081` | weiterhin kaputt |
| C | Statt Proxy-Automation nur Display-Update pro Track-Schritt | `0b1a5420d238735e92a21bbcd3fe68ce` | **alle** Track-Q-Links ohne Funktion |
| D | Display-Update zurückgenommen; Group-Slots `automatable=true`; Suche nur noch in der passenden Gruppe | `46df7fc71baf996347f1e133e9a2c672` | Macro/Filter 2 bis Note-On, Filter 1 tot |
| E | Cache-Frühausstieg in `syncGroupTargets` entfernt; Ziele bei jedem Refresh neu berechnen | `da41db19fd6e358e761483cdc52a05fd` | **unverändert** |

Wichtig: Versuch C zeigt, dass ein **Display-Update pro Track-Schritt** die Force-UI so stark belastet, dass Q-Link-Gesten nicht mehr verarbeitet werden. Das ist ein eigener, bestätigter Regressionspfad — aber nicht die Ursache des ursprünglichen Filter-1-Problems.

---

## 3. Systemaufbau

### 3.1 Skin / Force-UI

Die Force-TUI liegt in `skins/TUI - Force.json` (generiert von `tools/generate_surface.py`). Der FILTER-Tab hat drei Mitglieder: **FILTER 1**, **FILTER 2**, **ROUTING**. Die Mitglieds-Buttons schreiben `Group 2 Page`, die Sektions-Buttons schreiben `Group 2 Section`.

Der sichtbare **Cutoff-Knopf** auf FILTER 1 ist so gebunden (gekürzt):

```json
{
  "componentData": {"name": "Cutoff", "type": "knob-fx", "data": {"handleName": "Data"}},
  "handle remapping": {
    "map": [
      {"key": "Data", "value": "WithName[Cutoff]/Parameter 1904"},
      {"key": "Target", "value": "Parameter 126"},
      {"key": "QTarget", "value": "Parameter 1904"}
    ]
  },
  "bounds": {
    "bounds": "24 102 394 156",
    "additionalInvalidatingHandles": ["IndexedEnabling/0/8/Parameter 1958"]
  }
}
```

Bedeutung:

- **Data = Group 2 Slot 1 (Index 1904)**: Das ist der Wert, den der sichtbare Knopf anzeigt und den die GUI beim Anfassen schreibt.
- **Target = Filter 1 Cutoff (Index 126)**: Der eigentliche Sound-Parameter; laut Generator-Kommentar ignoriert die MPC/Force dieses Feld für den Schreibpfad, es dient den Checks.
- **QTarget = 1904**: Q-Link-Ziel des Knopfs.
- Die Sichtbarkeit hängt an `Group 2 Section == 0` (SOUND).

FILTER 2 ist analog:

- Cutoff: Data `Group 2 Slot 1` (1904), Target 142.
- Resonance: Data 1905, Target 154.
- Drive: Data 1906, Target 143.
- Mix: Data 1907, Target 151.
- On: Data 1908, Target 153.
- Model: Data 1909, Target 152.

Auf FILTER 1:

- Cutoff 1904 → 126
- Resonance 1905 → 138
- Drive 1906 → 127
- Mix 1907 → 135
- On 1908 → 137
- Model 1909 → 136

Wichtig: **Derselbe Group-Slot 1904** zeigt je nach `Group 2 Page` einen anderen Parameter:

- Seite FILTER 1 (Group 2 Page = 0), Section SOUND (0): `filter_1_cutoff` (126)
- Seite FILTER 2 (Group 2 Page = 1), Section SOUND (0): `filter_2_cutoff` (142)
- Seite FILTER 1, Section ROUTING (1): `filter_1_style`
- Seite FILTER 2, Section ROUTING (1): `filter_2_style`

### 3.2 Q-Links-Datei

`skins/Q-Links - Force.json` enthält zwei feste Maps:

**Screen Mode Q-Links** (Auszug):

- Tab 3 / SubTab 1 (FILTER): Q-Link 1..8 = 1904..1911
- Tab 1 / SubTab 1 (HOME): Q-Link 1..8 = 1884..1891
- Tab 2 / SubTab 1 (OSC): 1894..1901
- Tab 4 (ENV): 1914..1921
- Tab 5 (MOD): 1924..1931
- Tab 6 (FX): 1934..1941

**Program Mode Q-Links:**

```text
Q-Link 1  = 277  (macro_control_1)
Q-Link 2  = 278
Q-Link 3  = 279
Q-Link 4  = 280
Q-Link 5  = 126  (filter_1_cutoff)
Q-Link 6  = 138  (filter_1_resonance)
Q-Link 7  = 142  (filter_2_cutoff)
Q-Link 8  = 154  (filter_2_resonance)
Q-Link 9  = 911
Q-Link 10 = 913
Q-Link 11 = 914
Q-Link 12 = 915
Q-Link 13 = 772
Q-Link 14 = 0
Q-Link 15 = 631
Q-Link 16 = 629
```

**Unbekannt ist, welche Map der Track-Modus verwendet.** Die Datei enthält nur „Screen Mode Q-Links“ und „Program Mode Q-Links“. Der Nutzer spricht von „Track Q-Link“; es ist nicht belegt, ob die Force dafür die Program-Mode-Map, eine gelernte Zuordnung oder die sichtbaren Screen-Slots verwendet. Genau das ist die wichtigste offene Messfrage.

Der Code kommentiert seit 0.3.34, die Force-Tabbar gebe jeder Gruppe einen eigenen Q-Links.json-Eintrag; in der Datei existiert aber **keine Track-Mode-Sektion**. Falls die Force im Track-Modus eine projekt- oder tracklokale Q-Link-Zuordnung verwendet, ist diese für das Plugin nicht sichtbar und muss am Gerät ausgelesen werden.

### 3.3 Relevante Parameter-Indizes

Aus `build/params.json` (2052 Parameter):

| Index | Name (zur Laufzeit) | Automatable | Rolle |
|---:|---|---|---|
| 126 | `filter 1 cutoff` | ja | Engine-Parameter |
| 127 | `filter 1 drive` | ja | Engine |
| 135 | `filter 1 mix` | ja | Engine |
| 136 | `filter 1 model` | ja | Engine |
| 137 | `filter 1 on` | ja | Engine |
| 138 | `filter 1 resonance` | ja | Engine |
| 142 | `filter 2 cutoff` | ja | Engine |
| 143 | `filter 2 drive` | ja | Engine |
| 151 | `filter 2 mix` | ja | Engine |
| 152 | `filter 2 model` | ja | Engine |
| 153 | `filter 2 on` | ja | Engine |
| 154 | `filter 2 resonance` | ja | Engine |
| 277 | `macro control 1` | ja | Engine |
| 278 | `macro control 2` | ja | Engine |
| 279 | `macro control 3` | ja | Engine |
| 280 | `macro control 4` | ja | Engine |
| 1862 | `UI Group` | nein | Navigation |
| 1863 | `UI Page` | nein | Navigation |
| 1864 | `UI Section` | nein | Navigation |
| 1865 | `UI Control 1` | nein | MPC-Screen-Proxy |
| 1871 | `UI Control 7` | nein | MPC-Screen-Proxy |
| 1903 | `Group 2 Page` | nein | Force-Mitglieds-Buttons |
| 1904 | `Cutoff` (dynamisch umbenannt) | **ja** | Group 2 Slot 1 |
| 1905 | `Resonance` | ja | Group 2 Slot 2 |
| 1906 | `Drive` | ja | Group 2 Slot 3 |
| 1907 | `Mix` | ja | Group 2 Slot 4 |
| 1908 | `On` | ja | Group 2 Slot 5 |
| 1909 | `Model` | ja | Group 2 Slot 6 |
| 1910 | `Unused` | ja | Group 2 Slot 7 |
| 1911 | `Unused` | ja | Group 2 Slot 8 |
| 1912 | `Unused` | ja | Group 2 Slot 9 (nicht in den 8 Screen-Q-Links) |
| 1958 | `Group 2 Section` | nein | Force-Sektions-Buttons |

Die Group-Slots werden zur Laufzeit nach ihrem Ziel umbenannt (`syncSlotNames`), damit der Force-Q-Link-Strip „Cutoff“ statt „Group 2 Slot 1“ anzeigt.

### 3.4 SurfaceMap (relevante Seiten)

Aus `src/SurfaceMap.h`:

```text
Group 0 „Home“
  Section 0 PLAY:    Home Master, Voices, Home Cutoff, Home Resonance, Home Attack, Home Release
  Section 1 PLAY 2:  Home Unison, Home Detune
  Section 2 MACROS:  macro_control_1, macro_control_2, macro_control_3, macro_control_4

Group 2 „Filter 1“
  Section 0 SOUND:     filter_1_cutoff, filter_1_resonance, filter_1_drive, filter_1_mix, filter_1_on, filter_1_model
  Section 1 ROUTING:   filter_1_style, filter_1_blend, filter_1_blend_transpose, ...
  Section 2 ROUTING 2: filter_1_formant_transpose, filter_1_formant_x, filter_1_formant_y, filter_1_keytrack

Group 2 „Filter 2“
  Section 0 SOUND:     filter_2_cutoff, filter_2_resonance, filter_2_drive, filter_2_mix, filter_2_on, filter_2_model
  Section 1 ROUTING:   filter_2_style, ...
  Section 2 ROUTING 2: filter_2_formant_transpose, ...

Group 2 „Routing“ (chart „routing“)
  Section 0 ROUTING: leer (eigene Routing-Seite)
```

Wichtig: **Macro 1 liegt nur in HOME/MACROS (Gruppe 0, Section 2).** In der FILTER-1-Ansicht ist es nicht sichtbar. Wenn ein Track-Q-Link Macro 1 schreibt, kann er entweder direkt den Engine-Parameter 277 schreiben oder über einen Group-Slot der Gruppe 0 (nur wenn deren aktueller Section-Handle auf MACROS steht).

---

## 4. Plugin-Architektur und aktueller Code

### 4.1 Navigation / Group-Slots

`src/FullNavigation.inc`, `createNavigation()`:

- Erzeugt `UI Group`, `UI Page`, `UI Section` (nicht automatisierbar).
- Erzeugt für jede Gruppe 0..6 einen `Group N Page`-Handle und neun `Group N Slot i`-Parameter.
- Die Group-Slots waren ursprünglich `automatable=false`; seit Versuch D sind sie **`automatable=true`**:
  ```cpp
  auto s=mpc::floatParam(...,0,1,0);
  s.automatable=true;
  addParam(s);
  ```
- Die `Group N Page`/`Group N Section`-Handles bleiben nicht automatisierbar.
- Initialisiert `groupTargets_[g][i]` aus der Default-Page/Section jeder Gruppe.

`groupTargets_` ist ein `std::array<std::array<std::atomic<int>,16>,7>`: Für jeden Group-Slot der Ziel-Engine-Parameter.

`syncGroupTargets(int group)` (aktuell):

```cpp
inline void Vitaleon::syncGroupTargets(int group){
    if(group<0||group>6||groupPage_[group]<0)return;
    const int last=std::max(0,int(param(groupPage_[group]).max));
    const int page=groupMemberPage(group,mpc::clamp(getInt(groupPage_[group]),0,last));
    const auto& sections=surfaceViews_[size_t(page)].sections;
    if(sections.empty()){ /* alle 16 = -1 */ return; }
    const int shown=groupSection_[group]>=0
        ? getInt(groupSection_[group])
        : (size_t(page)<rememberedSections_.size()?rememberedSections_[size_t(page)]:0);
    const int section=mpc::clamp(shown,0,int(sections.size())-1);
    // KEIN Cache-Frühausstieg mehr (Versuch E):
    groupPageSeen_[group].store(page);
    groupSectionSeen_[group].store(section);
    const auto& targets=sections[size_t(section)];
    for(int i=0;i<16;++i)
        groupTargets_[group][i].store(i<int(targets.size())?targets[i]:-1);
}
```

`refreshNavigation()` läuft **auf dem Audio-Thread** (über `refreshProxies()` am Ende jedes `process()`-Blocks) und macht:

1. `syncGroupTargets(g)` für alle 7 Gruppen.
2. `publishNormalised(ui_knob_i, uiTargets_[i])` für die 16 UI-Controls.
3. `publishNormalised(groupSlot_[g]+i, groupTargets_[g][i])` für **alle** 7 Gruppen, alle 9 Slots.
4. Zusätzlich den sichtbaren Tab-Bank-Slot (Gruppe aus `uiPage_`, bei MOD Gruppe 4/6 gemeinsam).

Das ist wichtig: **Jeder Audio-Block schreibt alle Group-Slots aus `groupTargets_` neu.** Wenn ein Q-Link an einen Group-Slot gebunden ist und `groupTargets_` nicht exakt denselben Parameter enthält, wird der Q-Link-Wert im nächsten Block überschrieben.

Der `moving`-Guard in `refreshNavigation()` gilt außerdem nur für die 16 UI-Controls, **nicht für die Group-Slots**: Group-Slots werden immer publiziert, auch während ein Q-Link gedreht wird.

### 4.2 Group-Slot-Schreibpfad

`applySlot(int slot,float plain,int group)`:

```cpp
int target = group>=0
    ? slotDisplayTarget(group,slot)
    : uiTargets_[slot].load();
if(target<0) return true;          // stiller No-Op!
...
writingSlot_=true;
setNormalised(target,plain);       // schreibt den Engine-Parameter
writingSlot_=false;
if(param(automated).automatable){
    slotAutomated_[slot].store(automated);
    noteLive(-1,automated,-1);      // Engine → Host/Q-Link-Anzeige
}
slotEditMs_.store(nowMs());
```

`slotDisplayTarget(group,slot)`:

```cpp
const int page=uiPage_>=0?clamp(getInt(uiPage_),...):-1;
const int visible=page>=0?surfaceViews_[page].group:-1;
const bool shared=visible==4||visible==6;
const int bank=shared?4:visible;
if(group==bank)
    return shared ? uiTargets_[slot].load()
                  : groupTargets_[group][slot].load();
return groupTargets_[group][slot].load();
```

Der Group-Slot-Pfad in `navigationChanged` ruft vor `applySlot` noch `syncGroupTargets(g)` auf. Wenn `slotDisplayTarget` -1 liefert, kehrt `applySlot` **ohne Wirkung** zurück: Der Q-Link scheint tot, der Slot bleibt 0.

### 4.3 Track-Engine → Screen-Slot-Spiegelung

`parameterChanged(index,plain)` in `src/FullControls.inc`:

- Läuft bei jedem Host-Parameter-Schreibvorgang (auch Track-Q-Link).
- `navigationChanged`/`tableChanged`/`sampleChanged`/`storageChanged` werden zuerst bearbeitet; Group-Slot-Schreibvorgänge enden dort.
- Für **automatisierbare Engine-Parameter** (z. B. 126, 142, 277) läuft danach die Spiegelung:

```cpp
if(!writingSlot_ && param(index).automatable){
    int proxy=-1,group=-1;
    for(int i=0;i<16;++i)
        if(uiTargets_[i].load()==index){ proxy=uiKnobs_+i; break; }

    const int page=uiPage_>=0?clamp(getInt(uiPage_),...):-1;
    const int visible=page>=0?surfaceViews_[page].group:-1;

    for(int pass=0;pass<2&&group<0;++pass)
      for(int g=0;g<7&&group<0;++g){
        if((pass==0&&g!=visible)||(pass==1&&g==visible))continue;
        if(groupSlot_[g]<0||groupPage_[g]<0)continue;
        const int shownPage=groupMemberPage(g,clamp(getInt(groupPage_[g]),...));
        const auto& sections=surfaceViews_[shownPage].sections;
        if(sections.empty())continue;
        const int shown=groupSection_[g]>=0
            ? getInt(groupSection_[g])
            : rememberedSections_[shownPage];
        const int section=clamp(shown,0,sections.size()-1);
        const auto& targets=sections[section];
        for(int i=0;i<9;++i)
            if(i<targets.size() && targets[i]==index){ group=groupSlot_[g]+i; break; }
        if(group>=0)
            for(int i=0;i<16;++i)
                groupTargets_[g][i].store(i<targets.size()?targets[i]:-1);
      }
    if(group>=0) publishNormalised(group,getNormalised(index));
    if(proxy>=0||group>=0) noteLive(proxy,-1,group);
}
```

`noteLive(proxy,target,group)` setzt die Live-Meldung; der Service-Thread sendet sie gedrosselt (`kSlotLiveMs=40` ms) per `notifyHostParameterChanged()` = `audioMasterAutomate`. Danach wird `browserDisplayDirty_` gesetzt, der Service-Loop ruft `requestDisplayUpdate()` auf.

**Wichtig:** Die Spiegelung sendet die Group-Slot-Automation, nicht nur ein Display-Update. Die Group-Slots sind seit Versuch D automatisierbar; laut SDK-Hostvertrag darf die Force nur automatisierbare Parameter als Automation annehmen.

**Code-Widerspruch, möglicherweise entscheidend:** Der Kommentar direkt über diesem Block sagt:

> „A Track QControl writes the sound parameter directly. […] **No proxy automation here: that closes a loop through the Force's touch knob.**“

Der Block sendet bei `group>=0` aber `noteLive(...)`, und `flushSlotNotifications()` ruft `notifyHostParameterChanged(group)` auf — also **doch** eine Proxy-Automation auf den Group-Slot. Entweder ist der Kommentar veraltet, oder hier wurde bewusst eine als gefährlich markierte Rückkopplung wieder eingebaut. Das passt zur Nutzervermutung „feedback“ und sollte im Trace priorisiert geprüft werden.

### 4.4 Host-Meldungen

- `notifyHostParameterChanged(index)` → `audioMasterAutomate(index)`.
- `requestDisplayUpdate()` → `audioMasterUpdateDisplay`, baut die UI-Seite neu auf und liest Namen/Displaytexte.
- `flushSlotNotifications()` sendet:
  - `liveTarget` (Engine-Parameter),
  - `liveProxy` (UI-Control),
  - `liveGroup` (Group-Slot),
  - zusätzlich `slotAutomated_` nach Ruhe (300 ms),
  - `bankChanged_`.
- Bei gesetztem `proxy`/`group` wird `browserDisplayDirty_` gesetzt.

### 4.5 Note-On / Audio-Refresh

`process()` ruft am Ende des normalen Audio-Blocks `refreshProxies()` auf, das `refreshNavigation()` einschließt. (Bei einer geparkten Service-Transaktion kehrt `process()` vorher zurück; dann läuft kein Refresh.) Vor dem ersten Note kann die Force den Plugin-Audio-Callback jedoch nicht oder nur selten aufrufen; nach dem ersten Note läuft er sicher. Das erklärt zeitliche Sprünge „erst nach einer Taste“.

Zusätzlich:
- `syncFullControls()` liest alle Parameter und schreibt sie in die Engine.
- `fxBypass_` kann Effekte abschalten, wenn ihre Mix-Parameter und alle beteiligten Makros 0 sind; es setzt aber keine Makro-Parameter.
- Ein Note-On selbst setzt keine Makro-/Cutoff-Parameter im Code.

---

## 5. Was sicher verifiziert ist

### 5.1 Native Testsuite

Befehl:

```bash
MPC_SDK=/Users/ansolas/DEV/PHRASE-DIGGA/mpc/.sdk \
python3 tests/run_full_checks.py
```

Ergebnis: `SUITE_STATUS=0`.

Relevante PASS-Zeilen:

```text
PASS a Track QControl announces the automatable screen slot
PASS a Track QControl on filter 2 cutoff moves the FILTER 2 screen knob and its display
PASS a Track QControl tells the filter screen knob even when the plugin's page is still HOME
PASS a stale cached group target is rebuilt from the host page before the screen knob is notified
PASS the audio refresh repairs a stale group target without a parameter change
```

Diese Tests laufen im **Native-Host-Simulator**. Sie beweisen die Plugin-interne Logik, aber **nicht**, welchen Parameter die Force im Track-Modus schreibt oder wie sie GUI-Automation behandelt.

### 5.2 Build und Deploy

```bash
cd /Users/ansolas/DEV/PHRASE-DIGGA/mpc/.sdk
python3 tools/build.py plugins/Vitaleon
# BUILD_STATUS=0

cd /Users/ansolas/DEV/vitaleon
tools/deploy-force.sh --reboot
# DEPLOY_STATUS=0
```

Deployter Stand:

```text
arm32: da41db19fd6e358e761483cdc52a05fd
Content files: 564
skins: 1827
Favourites.json kept
MidiLearn.json kept
eine Installation, keine .old-/Stage-Reste
Force nach Reboot per SSH erreichbar
```

### 5.3 Was **nicht** verifiziert ist

- Welcher Parameter bei einem Track-Q-Link tatsächlich an `parameterChanged()` ankommt.
- Ob der beobachtete 0-Sprung die **Q-Link-Strip-Anzeige** oder den **GUI-Knopf** betrifft. Macro 1 ist in der FILTER-1-Ansicht laut SurfaceMap gar nicht sichtbar; möglicherweise beobachtet der Nutzer den Q-Link-Strip und nicht einen Screen-Knopf.
- Welche Werte `Group N Page`, `Group N Section`, `UI Page`, `UI Section` auf dem Gerät während der FILTER-1-Ansicht haben.
- Ob die Force `audioMasterAutomate` für Group-Slots nach der Umstellung auf `automatable=true` tatsächlich annimmt.
- Ob die Force den Group-Slot nach Plugin-Automation zurückschreibt (Echo/Loop).
- Ob die Note-On-Sprünge von Automation-Lanes, vom Audio-Refresh oder von der Q-Link-Zuordnung kommen.
- Ob der Track-Modus die Program-Mode-Map, die Screen-Mode-Map oder gelernte Zuordnungen nutzt.

---

## 6. Hypothesen, sortiert nach Plausibilität

### H1 – Der Track-Q-Link schreibt den Engine-Parameter; die Anzeige hängt aber am Group-Slot, und `refreshNavigation()` überschreibt ihn

**Evidenz:**
- Screen-Modus funktioniert, weil die Force dort den Group-Slot selbst schreibt.
- Track-Q-Links sind in `Program Mode Q-Links` auf Engine-Parameter gemappt (126, 142, 277).
- Der sichtbare Knopf ist aber an `Data = 1904` gebunden.
- `refreshNavigation()` schreibt **jeden Audio-Block** alle Group-Slots aus `groupTargets_`.
- Der Sprung tritt erst nach einem Note auf — also wenn der Audio-Thread sicher läuft.

**Vorhersage:** Wenn man den Track-Q-Link dreht, kommt `parameterChanged(126/142/277)`; der Group-Slot wird vom Plugin gespiegelt, aber im nächsten Block aus `groupTargets_` überschrieben, wenn das Ziel nicht exakt passt.

**Prüfung:** Trace des `index` in `parameterChanged` und der Group-Ziele.

### H2 – Der Track-Q-Link schreibt den Group-Slot, und `slotDisplayTarget()` liefert das falsche Ziel (oder -1)

**Evidenz:**
- Der Q-Link-Strip der Force zeigt Group-Slots; die `QTarget`-Bindung des Knopfs ist 1904.
- Wenn der Track-Modus gelernte Screen-Zuordnungen nutzt, schreibt er 1904/1905/…, nicht 126/142.
- `applySlot()` kehrt bei `target<0` still zurück; der Q-Link wäre tot.
- `slotDisplayTarget()` hängt von `uiPage_` und `groupTargets_` ab; beide können auf der Force stale sein.

**Vorhersage:** Der Trace zeigt `parameterChanged(1904)` (oder einen anderen Slot), und `slotDisplayTarget()` liefert -1 oder den falschen Filter.

**Prüfung:** Trace `index`, `group`, `slot`, `target` in `applySlot`.

### H3 – Die Group-Page/Section-Handles der Force sind beim nativen Tab-Wechsel stale

**Evidenz:**
- Die Force-Tabs (HOME, OSC, FILTER, …) sind native Tabs; der Plugin-Code kommentiert mehrfach, dass die Force Tab-Wechsel nicht zuverlässig zurückmeldet.
- `Group N Page`/`Group N Section` werden nur von den **Mitglieds-/Sektions-Buttons** geschrieben, nicht vomnativen Tab-Bar.
- `syncGroupTargets()` vertraut genau diesen Handles.
- `uiPage_` kann gleichzeitig einen anderen Wert haben.

**Vorhersage:** `groupPage_2`/`groupSection_2` passen nicht zu dem, was auf dem Bildschirm sichtbar ist; `groupTargets_` zeigt auf einen anderen Parameter.

**Prüfung:** Trace der Handle-Werte und Vergleich mit der sichtbaren Seite.

### H4 – Note-On startet eine Automation-Lane oder einen Transport, die den Parameter auf 0 schreiben

**Evidenz:**
- Der Nutzer beschreibt: „funktioniert bis ich eine Taste anschlage, dann springt der Wert sofort auf 0“.
- Das ist auch das klassische Verhalten, wenn eine Automation-Lane beim Start des Transports einen gespeicherten 0-Wert schreibt.
- Die Force kann Track-Automation für die Q-Links aufzeichnen.

**Vorhersage:** Der Sprung tritt nur auf, wenn der Sequencer/Transport läuft oder eine Automation-Lane existiert; der Trace zeigt ein `setParameter` ohne Q-Link-Drehbewegung.

**Prüfung:** Force-Projekt ohne Automation-Lanes testen; Trace mit Zeitstempeln.

### H5 – Feedback-Loop zwischen GUI-Knopf und Q-Link

**Evidenz:**
- Der GUI-Knopf `Data=1904`, `Target=126`; der Q-Link kann denselben Slot schreiben.
- Das Plugin sendet `audioMasterAutomate(1904)`; wenn die Force das als GUI-Touch zurückgibt, schreibt der Knopf wieder 126, was erneut 1904 spiegelt.
- Versuch C (nur Display-Update) hat gezeigt, dass die UI auf häufige Updates empfindlich reagiert.
- Der Nutzer vermutet selbst „feedback“. Der Quellkommentar bezeichnet Proxy-Automation ausdrücklich als Loop-Gefahr, der aktuelle Code führt sie aber aus (siehe 4.3).

**Vorhersage:** Der Trace zeigt eine schnelle Folge `126 → 1904 → 126 → 1904` oder ein sofortiges Zurückschreiben des Slots nach der Plugin-Automation.

**Prüfung:** Trace mit Richtung und Zeitstempel; Echo-Guard einbauen.

### H6 – Der Q-Link ist auf einen Proxy gebunden, der vom Audio-Refresh absichtlich zurückgesetzt wird

**Evidenz:**
- `refreshNavigation()` publiziert alle Group-Slots und UI-Controls aus den Zielen.
- Ein Q-Link auf einem nicht sichtbaren Tab (z. B. Macro 1 in FILTER-1-Ansicht) wird trotzdem jede Block aus `groupTargets_` aktualisiert.
- Wenn der Ziel-Slot nicht zu dem Parameter gehört, den der Q-Link schreibt, springt der Wert.

**Vorhersage:** Der Sprung tritt auch ohne Note auf, sobald der Audio-Callback läuft; die Verzögerung bis zum Note ist nur ein Artefakt des Host-Callbacks.

**Prüfung:** Trace der Slot-Werte pro Block; Audio-Callback künstlich starten (Note halten).

### H7 – Die Group-Slots als `automatable=true` haben die Q-Link-Zuordnung verändert

**Evidenz:**
- Vor Versuch D waren sie `automatable=false`; die Force konnte Plugin-Automation für sie nicht annehmen.
- Seit Versuch D sind sie automatisierbar; möglicherweise listet die Force sie nun in Automation-Lanes/Q-Link-Learn anders auf.
- Der Nutzer berichtet aber weiterhin die gleichen Symptome; ein bloßer Automatable-Flag-Effekt ist daher unwahrscheinlich als alleinige Ursache.

**Prüfung:** Force-Parameterliste/Automation-Lanes prüfen; Q-Link-Neuzuordnung beobachten.

---

## 7. Warum die bisherigen Fixes die Symptome nicht erklären

1. **Es wurde nie gemessen, welchen Parameter die Force im Track-Modus schreibt.** Alle Fixes basieren auf der Annahme „Track = Engine-Parameter“. Wenn Track tatsächlich Group-Slots schreibt, greifen die Engine-Spiegelungsfixes nicht.
2. **`refreshNavigation()` überschreibt Group-Slots jeden Block.** Das ist ein mächtiger Reset-Mechanismus, der jede Q-Link-Bewegung neutralisieren kann, wenn `groupTargets_` nicht exakt passt.
3. **`applySlot()` schweigt bei `target<0`.** Ein toter Q-Link hinterlässt keine Diagnose.
4. **Die Force-Page/Section-Handles sind keine verlässliche Beschreibung der sichtbaren Seite.** Der Code hat bereits mehrere Kommentare über stale `uiPage_` und Tab-Callbacks.
5. **Group-Slots sind gleichzeitig Anzeige und Schreibziel.** Ein Q-Link kann denselben Parameter auf zwei Wegen schreiben; ohne Richtungs-/Echo-Schutz entstehen Rückkopplungen.
6. **Die Tests simulieren einen kooperativen Host.** Sie können das Force-Verhalten von `audioMasterAutomate`, Tab-Handles und Track-Q-Link-Zuordnung nicht abbilden.

---

## 8. Empfohlene nächste Diagnose (Geräte-Trace)

Ohne Trace ist jede weitere Änderung Spekulation. Vorschlag: kleiner, **lock-free Ringpuffer** im Plugin, geschrieben aus `parameterChanged`/`applySlot`/`syncGroupTargets`, ausgelesen und in eine Datei geschrieben vom Service-Thread (nicht auf dem Audio-Thread loggen).

**Logpfad:** `mpc::pluginFolder()/vitaleon-debug.log`  
**Abruf:** `ssh -i ~/.ssh/akai-force root@192.168.178.23` → `/media/FORCE SSD/VST2 Plugins/Andersson Audio - VST - Vitaleon/vitaleon-debug.log`

**Zu protokollieren:**

- Zeitstempel, Event-Typ
- `index`, `plain`, `writingSlot_`
- `uiGroup_`, `uiPage_`, `uiSection_`, `uiBank_`, `uiModPage_`
- für jede Gruppe 0..6: `groupPage_[g]`, `groupSection_[g]`, `groupPageSeen_[g]`, `groupSectionSeen_[g]`
- `groupTargets_[g][0..8]` als Index + Name
- `uiTargets_[0..15]` als Index + Name
- in `applySlot`: `slot`, `group`, `slotDisplayTarget`, `target`, `automated`, `noteLive`-Argumente
- in der Spiegelung: gefundener `proxy`, `group`, `publishNormalised`-Wert
- in `flushSlotNotifications`: gesendete `target`/`proxy`/`group`-Indizes
- optional: eingehende `audioMasterAutomate`-Events (falls der Host sie zurückgibt)

**Reproduktion:**

1. FILTER 1 öffnen, **ohne Note**: Filter-1-Cutoff-Q-Link drehen; Log markieren.
2. Note anschlagen, Macro-1-Q-Link drehen; Log.
3. Filter-2-Cutoff-Q-Link drehen; Log.
4. Filter-1-Cutoff-Q-Link drehen; Log.
5. Nach FILTER 2 wechseln und wiederholen.
6. Nach HOME/MACROS wechseln und Macro-1-Q-Link wiederholen.

**Entscheidungsbaum:**

- Kommt `parameterChanged(126/142/277)`? → Track nutzt Engine-Map. Dann ist die Frage, warum die GUI nicht folgt bzw. warum der Refresh den Slot überschreibt.
- Kommt `parameterChanged(1904/1905/…)`? → Track nutzt Group-Slots. Dann ist `slotDisplayTarget`/`groupTargets` das Problem.
- Kommt ein `setParameter` **ohne** Q-Link-Drehbewegung nach einem Note? → Automation-Lane/Transport.
- Wird direkt nach `noteLive(group)` derselbe Group-Slot mit 0 zurückgeschrieben? → Echo/Loop.
- Sind `groupPage_2`/`groupSection_2` beim Drehen anders als die sichtbare Seite? → Handle-/Tab-Problem.
- Ist `slotDisplayTarget` -1? → stiller No-Op; Q-Link tot.

---

## 9. Fragen an die analysierende KI

1. Welche Semantik hat der **Track-Q-Link-Modus** auf der Akai Force? Verwendet er die `Program Mode Q-Links`, die `Screen Mode Q-Links` oder eine gelernte Zuordnung?
2. Ist es auf der Force zulässig, einen **nicht sichtbaren Group-Slot** per `audioMasterAutomate` zu aktualisieren, während der sichtbare Q-Link auf einem anderen Tab liegt?
3. Sollte ein Screen-Knopf für **statische SOUND-Sektionen** (`Filter 1 Cutoff`, `Resonance`, `Drive`, `Mix`) direkt an den Engine-Parameter gebunden werden (`Data = Parameter 126`) statt an den Group-Slot? Welche Nebenwirkungen hätte das für den Screen-Modus?
4. Ist die Kombination `Data = Group-Slot`, `Target = Engine-Parameter`, `QTarget = Group-Slot` auf der Force überhaupt sauber supportet, oder erzeugt sie genau den beobachteten Rückkanal?
5. Sollte `refreshNavigation()` Group-Slots **nur dann** publizieren, wenn sie nicht gerade von einem Q-Link bewegt werden (`slotEditMs_`/`moving`), oder ganz auf sichtbare Gruppen beschränkt werden?
6. Ist der beobachtete Note-On-Sprung eher ein **Audio-Refresh-Artefakt** oder eine **Automation-Lane**?
7. Welche Architektur empfehlen Sie für die Doppelrolle „Engine-Parameter direkt“ vs. „Screen-Proxy“: separater Anzeige-Parameter, direkte Engine-Bindung, oder Q-Link-Automation mit Echo-Guard?

---

## 10. Anhang: exakte Befehle und Pfade

### Test / Build / Deploy

```bash
MPC_SDK=/Users/ansolas/DEV/PHRASE-DIGGA/mpc/.sdk \
python3 /Users/ansolas/DEV/vitaleon/tests/run_full_checks.py

cd /Users/ansolas/DEV/PHRASE-DIGGA/mpc/.sdk
python3 tools/build.py plugins/Vitaleon

cd /Users/ansolas/DEV/vitaleon
tools/deploy-force.sh --reboot
```

### Force-Zugriff

```bash
ssh -i ~/.ssh/akai-force root@192.168.178.23
cd "/media/FORCE SSD/VST2 Plugins/Andersson Audio - VST - Vitaleon"
md5sum VST/vitaleon-arm32.so
```

### Relevante Dateien

```text
src/FullNavigation.inc      createNavigation, syncGroupTargets, slotDisplayTarget,
                            applySlot, navigationChanged, refreshNavigation, noteLive,
                            flushSlotNotifications
src/FullControls.inc        parameterChanged, Track→Screen-Spiegelung, refreshProxies
src/FullSynth.h             groupTargets_, groupPageSeen_, groupSectionSeen_,
                            slotAutomated_, live*-Atome, Test-Hooks
src/SurfaceMap.h            Seiten/Sections/Slot-Ziele
skins/TUI - Force.json      Force-Skin, Cutoff-Bindings
skins/Q-Links - Force.json  Screen-/Program-Mode-Q-Link-Maps
tools/generate_surface.py   erzeugt Force-Skin und Q-Links
tests/full_checks.cpp       Native-Host-Simulation, Q-Link-Tests
```

### Getestete PASS-Zeilen (Auszug)

```text
PASS a Track QControl announces the automatable screen slot
PASS a Track QControl on filter 2 cutoff moves the FILTER 2 screen knob and its display
PASS a Track QControl tells the filter screen knob even when the plugin's page is still HOME
PASS a stale cached group target is rebuilt from the host page before the screen knob is notified
PASS the audio refresh repairs a stale group target without a parameter change
```

### Wichtige Erkenntnis aus dem SDK-Hostvertrag

`docs/host-contract.md` sagt:

> „Can be automated“ für jeden Parameter (gecacht; nur Parameter, die Ja antworten, können automatisiert werden oder in Automation-Lanes erscheinen).

Daraus folgt: Ein `audioMasterAutomate` auf einen **nicht automatisierbaren** Group-Slot wird von der Force voraussichtlich ignoriert. Deshalb wurden die Group-Slots in Versuch D auf `automatable=true` gesetzt. Ob die Force sie danach tatsächlich annimmt, ist **nicht** geräteverifiziert.

---

## 11. Fazit für die Analyse

Der Fehler ist nicht mehr sinnvoll durch weitere blinde Änderungen an `groupTargets_` oder am Display-Update zu lösen. Die entscheidenden Unbekannten sind:

1. **Welcher Parameter kommt im Track-Modus tatsächlich an?**
2. **Welche Page/Section-Handles hat die Force während der FILTER-1-Ansicht?**
3. **Wird der Group-Slot nach einer Plugin-Automation vom Host zurückgeschrieben?**
4. **Passiert der Note-On-Sprung im Audio-Refresh oder durch eine Automation-Lane?**

Ein Geräte-Trace mit den oben genannten Feldern beantwortet alle vier Fragen. Erst danach sollte die Architektur entschieden werden: direkte Engine-Bindung für statische SOUND-Knöpfe, separater Anzeige-Parameter, oder Group-Slot-Spiegelung mit Echo-Guard.
