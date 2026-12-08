# ctr64 compatibility list

What is known about each game on a **New 3DS** (Old 3DS: see the end).

Status: **Perfect** (full speed, no known issue) · **Playable** (minor issues) · **Issues**
(playable with clear problems) · **Broken** (crash, freeze, can't get in game) · **Runs** (boots and
plays fine in a short test, not played at length) · **?** (not tested)

Speed: boot or intro / gameplay, from a test of every game listed here (- = not in the test) with a 0.9.5 build on a New
3DS (December 2026), measured against the real console's 60 frames per second (50 for European
games); 100% is full speed. None of the 304 tested games crashed or froze. Notes only where there
is something to say.

| Game | Status | Speed | Notes |
|---|---|---|---|
| 007 - The World is Not Enough | Runs | 100% / 100% |  |
| 1080 Snowboarding | Playable | 100% / 91% | ~50% with stutter (forum, 0.9.1). It waits for its threads in a loop around osYieldThread; 0.9.2-dev skips that loop while it only returns to the same thread: HW 0.9.2-dev 60 VI/s (was 51), game 30 fps. 0.9.2: full speed, near perfect (forum) |
| AeroFighters Assault | Runs | 100% / 100% |  |
| AeroGauge | Runs | 100% / 100% |  |
| Aidyn Chronicles - The First Mage | Runs | 100% / 100% |  |
| All-Star Baseball 2000 | Runs | 100% / 100% |  |
| All-Star Baseball 2001 | Runs | 100% / 100% |  |
| All-Star Baseball '99 | Runs | 100% / 100% |  |
| All Star Tennis '99 | Runs | 100% / 100% |  |
| Animal Forest (Animal Crossing, fan translation) | Issues | 100% / 100% | Good speed, drops too often; horizontal/vertical line glitches while walking; drops on room change; froze in Tom Nook's store after ~1 h. HW 0.9.2-dev: boot to the K.K. intro ~100% (the 1 h freeze in Nook's store not retested). 0.9.2: full speed (forum) |
| Armorines - Project S.W.A.R.M. | Runs | 100% / 100% |  |
| Army Men - Air Combat | Runs | 100% / 100% |  |
| Army Men - Sarge's Heroes | Runs | 100% / 100% |  |
| Army Men - Sarge's Heroes 2 | Runs | 100% / 100% |  |
| Asteroids Hyper 64 | Runs | 100% / 100% |  |
| Automobili Lamborghini | Runs | 100% / 100% |  |
| Banjo-Kazooie | Perfect | 100% / 100% | Runs really well; near perfect, minimal occasional stutter (played to Mumbo's Mountain). The intro's jigsaw pieces were black; frames are now copied for them (fixed, HW; gameplay still fine). HW 0.9.3: the intro runs at 100% (was ~96%) |
| Banjo-Tooie | Playable | 100% / 100% | Gray square around Banjo, slow (forum, 0.9.1). HW 0.9.2-dev: Spiral Mountain 59.2 VI/s (min 51); the square not seen in our runs or in play. 0.9.2: graphics good, choppy (forum) |
| Bassmasters 2000 | Runs | 100% / 100% |  |
| Batman Beyond - Return of the Joker | Runs | 100% / 100% |  |
| BattleTanx | Runs | 100% / 100% |  |
| BattleTanx: Global Assault | Playable | 100% / 100% | Crashed (data abort) about 16 seconds after boot, at the title screen, every time (GitHub, 0.9.3, New 3DS XL): the recompiler sent the return from a function call into a block's constant data. Fixed in 0.9.4; HW 0.9.4: boots through the title into the attract demo and plays well, no crash (GitHub #21) |
| Battlezone - Rise of the Black Dogs | Runs | 100% / 78% |  |
| Beetle Adventure Racing! | Playable | 100% / 100% | Good; minor graphics glitches; small drops (e.g. crashing into a wall). HW 0.9.2-dev: intro/demo/main menu 100% (race not reached) |
| Big Mountain 2000 | Runs | 100% / 100% |  |
| Bio F.R.E.A.K.S. | Runs | 100% / 100% |  |
| Blast Corps | Good | 100% / 100% | 0.9.1 froze in the bulldozer intro (two RDP interrupts merged when two display lists were in flight; fixed in rdp_core.c). Ground glitches fixed: light/shadow pools came out as black squares (8-bit frame buffer read as RGBA; now red-to-all like GLideN64) and, with anti-aliasing on HW only, whole ground patches were missing (huge off-screen triangles dropped by the 3DS rasterizer; now clipped to a guard band). HW 0.9.2-dev: intro and gameplay 96-98%, one heavy scene ~75%; boot to the first level ~100%, no crash (a 0.9.1 crash report in the first level came with the two-interrupt problem above). The whole-system freeze from the forum report not seen. 0.9.2: no freeze or crash, level select still a bit slow, levels fine (forum). 0.9.5: the N logo and title screen draw right |
| Blues Brothers 2000 | Runs | 100% / 100% |  |
| Body Harvest | Runs | 100% / 91% |  |
| Bomberman 64 | Playable | 100% / 100% | Wrong transparency (GitHub, 0.9.4); fixed in 0.9.5 (GitHub #30) |
| Bomberman 64: The Second Attack! | Perfect | 100% / 100% | Near perfect |
| Bomberman Hero | Playable | 100% / 100% | Minor slowdowns on scene changes and dying. HW 0.9.2-dev: boot to level select 100%, scene change 94% |
| Bottom of the 9th | Runs | 100% / 100% |  |
| Brunswick Circuit Pro Bowling | Runs | 100% / 100% |  |
| Buck Bumble | Runs | 100% / 100% |  |
| Bug's Life, A | Runs | 100% / 100% |  |
| Bust-A-Move 2 - Arcade Edition | Runs | 100% / 100% |  |
| Bust-A-Move '99 | Playable | 100% / 100% | Near perfect (0.9.0). 0.9.2: stutters for the first 30 s and at the start of every stage, then up to full speed (forum) |
| California Speed | Runs | 100% / 100% |  |
| Carmageddon 64 | Runs | 100% / 100% |  |
| Castlevania | Runs | 100% / 100% |  |
| Castlevania - Legacy of Darkness | Runs | 100% / 100% |  |
| Chameleon Twist | Playable | 100% / 100% | Almost perfect, minor visual glitches (forum; open). The picture was too dark (the game uses the N64's gamma setting); fixed in 0.9.3. USA v1.0 rejects the default Memory Pak at boot; 0.9.4 automatically disconnects it for this revision only (the game saves to cartridge EEPROM). USA v1.1 keeps the normal accessory default. Explicit `mupen64plus-pak1` choices in `options.txt` take precedence (GitHub #14) |
| Chameleon Twist 2 | Runs | 100% / 100% |  |
| Charlie Blast's Territory | Perfect | 100% / 100% | Near perfect |
| Chopper Attack | Runs | 100% / 100% |  |
| Clay Fighter 63 1-3 | Runs | 100% / 98% |  |
| Clay Fighter - Sculptor's Cut | Runs | 100% / 100% |  |
| Command & Conquer | Playable | 100% / 100% | ~99.5% in our run |
| Conker's Bad Fur Day | Issues | 100% / 100% | Boot to gameplay on HW: mostly 87-100%; rain intro ~68% and one cutscene stretch ~73% (both CPU and video bound); its 64 MB ROM is read from the SD card while it runs (0.9.2 loaded it whole). HW 0.9.3: lakeside gameplay ~84%. The character shadow was missing, in fragments or flickering: the game lifts it off the ground with the N64 viewport's depth, which was ignored; fixed in 0.9.3. 0.9.2: intro choppy, a bit better in game (forum) |
| Cruis'n Exotica | Runs | 100% / 100% |  |
| Cruis'n USA | Playable | 100% / 100% | Black screen after the title with threaded video (the game rewrites its drawing commands while they are still read); fixed in 0.9.3; the pause menu background checked on the 3DS and fine |
| Cruis'n World | Playable | 100% / 100% | ~17 fps in races on 0.9.3 (forum). HW 0.9.4: boots, menus and a race run, game ~28 fps with the speed limit off |
| CyberTiger | Runs | 100% / 100% |  |
| Dark Rift | Runs | 100% / 99% |  |
| Deadly Arts | Runs | 100% / 100% |  |
| Densha de GO! 64 | Playable | 100% / 100% | Scenery and trains were see-through and the name in the game list was garbled; both fixed in 0.9.3 (full speed in a reported scene). Voice commands through the 3DS microphone are new in 0.9.3 (hold Z while speaking). 0.9.4: the startup freeze with anti-aliasing on is fixed; boot through to gameplay checked on HW. 0.9.5: the fog and glare in the morning scenes are right |
| Destruction Derby 64 | Runs | 100% / 100% |  |
| Diddy Kong Racing | Perfect | 100% / 100% | Near perfect. 0.9.2: near full speed for the most part (forum) |
| Dinosaur Planet (prototype) | Playable | 100% / 100% | Use the community-patched ROM (the 2025 fan patch): the original leaked prototype ROM only shows a black screen (also on PC emulators). The patched ROM boots and plays on the 3DS; its fan-patch notice screen flickered because render buffers ran out of memory. 0.9.4: compact buffers fix the flicker, and a low-memory framebuffer readback crash is fixed; the notice screen was checked on HW |
| Disney's Tarzan | Runs | 100% / 100% |  |
| Donald Duck: Goin' Quackers | Issues | 100% / 100% | Picture froze after "New game", sound went on (forum, 0.9.0; HW 0.9.2-dev the same): the game rewrote a display list before the video thread had read it, its RDP interrupt was lost and it waited for it. Rescuing that wait unfroze it but left the game sending half its audio (slow, stuttering sound, HW playtest); its display lists now run on the CPU thread from the start, where no sync is lost. HW 0.9.2-dev: menus 90-100%, game past "New game". 0.9.2: starts and runs near full speed, but the stars cannot be picked up (forum; open) |
| Donkey Kong 64 | Playable | 100% / 93% | Major graphics glitches, major stutter (0.9.0-0.9.1). The intro (DK Rap) drew a red wall and no dancers since 0.9.0: the game switches the FPU register mode (Status.FR) and the recompiler took back code compiled for the other mode; fixed in 0.9.2-dev. Shade subdivision made 1 M triangles/s in the intro; capped. HW 0.9.2-dev: intro renders right at 70-100% (was 23%, one 39% stretch early on); gameplay on DK Isles (new game, walking and swimming) ~91%, renders right; video thread CPU-bound (display lists ~17 ms/VI, no single hotspot). Froze once in game on HW (cause unknown, not reproduced since). HW 0.9.2 profile: intro 23-56 VI/s, the video thread is the limit (3D drawing and frame buffer copies to and from RDRAM, ~31-41 ms per VI); camera jumps. 0.9.3: the game reads the depth buffer to see whether Kong is hidden and moved the camera because it found none; it gets one now, the camera is steady. HW 0.9.3: DK Rap ~100% (was ~68%), attract demos 58 VI/s average (was 45) |
| Doom 64 | Perfect | 100% / 100% | Near perfect (forum, 0.9.1). HW 0.9.2-dev: boot and menus 100% |
| Dr. Mario 64 | Perfect | 100% / 100% | Near perfect. Needs frame buffer emulation (on by default): with it off the background is garbage and the falling pills are hidden |
| Dual Heroes | Runs | 100% / 100% |  |
| Duck Dodgers Starring Daffy Duck | Playable | 100% / 100% | Stages stutter, 50-80% (forum). HW 0.9.2-dev: boot to the opening scene 100%; hub walking 100% (from a save state; stages not checked) |
| Duke Nukem 64 | Runs | 100% / 100% |  |
| Duke Nukem - ZER0 H0UR | Runs | 100% / 100% |  |
| Earthworm Jim 3D | Runs | 100% / 100% |  |
| ECW Hardcore Revolution | Runs | 100% / 100% |  |
| Elmo's Letter Adventure | Runs | 100% / 100% |  |
| Elmo's Number Journey | Runs | 100% / 84% |  |
| Excitebike 64 | Runs | 100% / 100% |  |
| Extreme-G | Playable | 100% / 100% | Runs great, some audio stutter (forum, 0.9.0). HW 0.9.2-dev: menus and first race 90-100%. 0.9.2: near perfect (forum) |
| Extreme-G XG2 | Runs | 100% / 100% |  |
| F-1 Pole Position 64 | Runs | 100% / 100% |  |
| F-1 World Grand Prix | Runs | 100% / 100% |  |
| F-Zero X | Playable | 100% / 100% | Runs great, a little audio stutter; black vehicles of 0.9.0 fixed in 0.9.1; Port Town start hitch (forum). HW 0.9.2-dev: menus and a Mute City race 89-100%, ~75% for a few seconds around the race start. 0.9.2: near full speed; with all 30 vehicles in view at the start about 10 frames are skipped for a moment, the sound stays clean (forum) |
| FIFA 99 | Playable | 100% / 100% | Decent speed (forum, 0.9.1). HW 0.9.4: a match runs at a steady 20 fps, the game's own frame rate under emulation (the New 3DS has room to spare); 10-15 fps reported with frame skip (forum, console not known yet) |
| FIFA - Road to World Cup 98 | Runs | 100% / 100% |  |
| FIFA Soccer 64 | Runs | 100% / 100% |  |
| Fighter Destiny 2 | Runs | 100% / 100% |  |
| Fighter's Destiny | Runs | 100% / 100% |  |
| Fighting Force 64 | Runs | 100% / 98% |  |
| Flying Dragon | Runs | 100% / 100% |  |
| Forsaken 64 | Runs | 100% / 100% |  |
| Fox Sports College Hoops '99 | Runs | 100% / 100% |  |
| Gauntlet Legends | Playable | 100% / 100% | ~20% speed (forum). Black screen with threaded video (all versions): its display lists branch to themselves; fixed in 0.9.2-dev (its display lists run on the CPU thread). 0.9.2-dev: the self-looping list is no longer restarted 35000 times a second, no 832x960 buffers. HW 0.9.2-dev: menus 96-99%, attract ~40%; gameplay was 28-46%: every frame the game asks its graphics task to yield (for audio) and the whole emulation waited for the video thread. A yield request no longer waits (the HLE never yields; the game waits for the task itself while its other threads run): gameplay 76-84%, the game drawing every other VI, audio underruns 357 -> 38 in the same run. 0.9.2: much better, still choppy, the status bar at the bottom is garbled (forum): the character portrait was a black box and the text lost its outline; fixed in 0.9.3. 0.9.3: 57-60 VI/s in the first room, also with the debug screen on |
| Gex 3 - Deep Cover Gecko | Runs | 100% / 100% |  |
| Gex 64 - Enter the Gecko | Runs | 100% / 100% |  |
| Glover | Perfect | 100% / 100% | Near perfect (forum, 0.9.1). HW 0.9.2-dev: boot, menus and name entry 90-100% |
| Goemon's Great Adventure | Runs | 100% / 100% |  |
| Golden Nugget 64 | Runs | 100% / 100% |  |
| GoldenEye 007 | Playable | 100% / 100% | 96.6-99.7% |
| GT 64 - Championship Edition | Runs | 100% / 100% |  |
| Harvest Moon 64 | Playable | 100% / 100% | Almost perfect, minor stutter. HW 0.9.2-dev: boot/title/name entry ~100%. 0.9.3: village and dialogue fine |
| Hercules - The Legendary Journeys | Runs | 100% / 100% |  |
| Hero of Law (hack) | Playable | 100% / 100% | Buildings were black (fixed in 0.9.4). Crashed in the 64 MB memory mode after loading a state (out of memory); fixed in 0.9.5 (GitHub #27) |
| Hexen | Runs | 100% / 100% |  |
| Hey You, Pikachu! | Playable | 100% / 100% | Talking to Pikachu works through the 3DS microphone (hold Z while speaking). Clear, higher voices are recognized more often than deep ones for now. The title screen ran at 101% with popping sound (the game queues one short sound buffer at a time and was told too late that the audio hardware could take the next one); fixed in 0.9.4, HW: 100%, clean sound |
| Hot Wheels Turbo Racing | Runs | 100% / 100% |  |
| Hybrid Heaven | Runs | 100% / 100% |  |
| Hydro Thunder | Playable | 100% / 100% | 50-100% (0.9.0); froze after ~15 min (forum, 0.9.1). HW 0.9.2-dev: menus 100%, first race 80-92% (video thread bound). Race freeze fixed: display lists now reported done ~1 ms after their start (the game marks the RSP busy only after handing over a frame; a 1000-count finish left the mark stuck and the next audio task waited forever); HW full race, no freeze. HW 0.9.3: first race 90-100% |
| Iggy's Reckin' Balls | Playable | 100% / 100% | Very glitched graphics, froze after a few seconds in game (forum, 0.9.1). HW 0.9.2: two crashes on the Iguana logo fixed (a background image indexed past a table; a vertex change past the 256-vertex buffer) and a whole-3DS freeze about one boot in six where the main menu appears (3D triangles out to w ~ 1e7, now clipped at the N64's limit w = 32768); 12 boots in a row clean; in-game glitches and freeze not seen; a third Iguana logo crash fixed (a 32-bit texture block load read past the end of RDRAM). Open: the intro and menus stutter (the game draws 40-48 frames/s on the logo at full VI speed; one ~3 s pause when the main menu first appears). HW 0.9.3: ~60 VI/s in the scenes checked. 0.9.4: the race track was drawn flat green (fog colour); it now shows its checkered texture (HW) |
| In-Fisherman Bass Hunter 64 | Runs | 100% / 100% |  |
| Indiana Jones and the Infernal Machine | Runs | 100% / 100% |  |
| Indy Racing 2000 | Runs | 100% / 100% |  |
| International Superstar Soccer 2000 | Runs | 100% / 100% |  |
| International Superstar Soccer 64 | Runs | 100% / 100% |  |
| International Superstar Soccer '98 | Runs | 100% / 100% |  |
| International Track & Field 2000 | Runs | 100% / 100% |  |
| Jeopardy! | Runs | 100% / 100% |  |
| Jeremy McGrath Supercross 2000 | Runs | 100% / 100% |  |
| Jet Force Gemini | Playable | 100% / 100% | ~99.5% in our run; stutter and audio stutter reported. 0.9.2: runs fine, but a screenshot from the Rosalina menu froze the 3DS (forum; open) |
| John Romero's Daikatana | Runs | 100% / 96% |  |
| Ken Griffey Jr.'s Slugfest | Runs | 100% / 100% |  |
| Killer Instinct Gold | Playable | 100% / 100% | HW 0.9.3: ~60 VI/s in the scenes checked |
| Kirby 64: The Crystal Shards | Playable | 100% / 100% | Glitches of 0.9.0 gone; minor drops (collecting shards). HW 0.9.2-dev: to the first level tutorial ~100%. A save state could freeze the game right after loading (its display lists came faster than they were reported done and filled the event queue); fixed in 0.9.3, HW. 0.9.4: Waddle Dee could show a second face on his back; texture clamping fixed, checked from a saved cutscene on HW |
| Knife Edge - Nose Gunner | Runs | 100% / 100% |  |
| Knockout Kings 2000 | Runs | 100% / 100% |  |
| Kobe Bryant's NBA Courtside | Runs | 100% / 100% |  |
| Legend of Zelda: Majora's Mask | Playable | 100% / 100% | 96.8-99.7% |
| Legend of Zelda: Ocarina of Time | Playable | 100% / 100% | ~99.9%, Dodongo's Cavern 95-100% |
| Legend of Zelda, The - Ocarina of Time - Master Quest | Runs | 100% / 100% |  |
| LEGO Racers | Runs | 100% / 100% |  |
| Mace - The Dark Age | Runs | 100% / 100% |  |
| Madden Football 64 | Runs | 100% / 100% |  |
| Madden NFL 2000 | Runs | 100% / 75% |  |
| Madden NFL 2001 | Runs | 100% / 99% |  |
| Madden NFL 2002 | Runs | 100% / 92% |  |
| Madden NFL 99 | Runs | 100% / 100% |  |
| Magical Tetris Challenge | Perfect | 100% / 100% | Near perfect |
| Major League Baseball Featuring Ken Griffey Jr. | Runs | 100% / 100% |  |
| Mario Golf | Good | 100% / 100% | 0.9.1 crashed entering a course (a missing depth buffer; fixed). Menus were 40% with AA (frame buffer shadow copies; now adaptive power-of-two storage). HW 0.9.2-dev: menus and course ~100% with AA. Earlier playtest: the console froze after a few shots with anti-aliasing, so 0.9.2 forced it off. 0.9.4 follows the AA setting again; a short saved-course test with repeated shots passed on HW. The shot transition's rectangle was black; frames are now copied for it (fixed, HW). 0.9.2: playable, a little choppy, the swing meter's timing is slightly off (forum). HW playtest: full-swing presses felt late, while putting felt accurate; timing feel has not been rechecked after the display-delay change. 0.9.4: the wind, yardage and lie percentage HUD texts were missing; fixed (HW) |
| Mario Kart 64 | Playable | 100% / 100% | ~94.5% with anti-aliasing, ~100% without; stutter between scenes and in menus |
| Mario Party | Runs | 100% / 100% |  |
| Mario Party 2 | Playable | 100% / 100% | Toad softlock fixed (forum). A save state damaged the game's code, so the game froze on a white screen at the next minigame; fixed in 0.9.5 (states made with 0.9.4 may already hold the damage: use the battery save or an older state). The 4-player minigame practice ran at 5 fps; now 15-17 fps at full speed. HW 0.9.5: board, minigame practice and back to the menu, played without problems |
| Mario Party 3 | Runs | 100% / 100% |  |
| Mario Tennis | Playable | 100% / 100% | ~75%; graphics fixed in 0.9.1; sometimes a match doesn't start (0.9.0). HW 0.9.2-dev: intro/menus were 45-55% (its 384x240 picture got 480-line buffers, 768x960 at 2x, rendered outside VRAM); fixed: now ~100% through intro and menus with anti-aliasing (matches not reached). Scene-change white fades covered only the top half with anti-aliasing on HW (a rectangle far bigger than the screen); fixed by cutting rectangles to the frame. With anti-aliasing matches run ~70% (its three 2x frame buffers do not fit in VRAM; ~100% without AA). HW 0.9.2 final test: player shadows still z-fight, the ball's trail lags, the VS screen ("1 set match") is very slow, in a match the top fifth of the screen flashes and gameplay is slow. HW 0.9.3: VS screen ~75% (was 10%); match with anti-aliasing 73% average (was 59%), ~90% outside of the long ball trails; shadows steady and no flashing in the scenes tried. Later 0.9.3: the game switches to 16-bit frame buffers a few seconds into a match, which fit into VRAM: match with anti-aliasing 78-100% after that. 0.9.3: player shadows in the intro were darker where two overlapped (drawn twice); fixed (HW) |
| Mega Man 64 | Runs | 100% / 100% |  |
| Mia Hamm Soccer 64 | Runs | 100% / 100% |  |
| Mickey's Speedway USA | Playable | 100% / 100% | Full speed most of the time in game; big drops in menus. HW 0.9.2-dev: to the house hub 96-100%. HW 0.9.3: ~60 VI/s in the scenes checked |
| Micro Machines 64 Turbo | Perfect | 100% / 100% | Near perfect |
| Midway's Greatest Arcade Hits Volume 1 | Runs | 100% / 100% |  |
| Mike Piazza's Strike Zone | Runs | 100% / 100% |  |
| Milo's Astro Lanes | Runs | 100% / 100% |  |
| Mischief Makers | Playable | 100% / 100% | A bit of stutter in game (forum, 0.9.1). HW 0.9.2-dev: 60 VI/s |
| Mission: Impossible | ? | 100% / 100% | The first 0.9.4 build crashed back to the HOME Menu in the first level (a recompiler bug: one kind of unaligned memory read was turned into an invalid instruction); fixed in the updated 0.9.4 build |
| Monaco Grand Prix | Runs | 100% / 100% |  |
| Monopoly | Runs | 100% / 100% |  |
| Monster Truck Madness 64 | Runs | 100% / 100% |  |
| Mortal Kombat 4 | Runs | 100% / 97% |  |
| Mortal Kombat Mythologies - Sub-Zero | Runs | 100% / 100% |  |
| Mortal Kombat Trilogy | Runs | 100% / 100% |  |
| MRC - Multi Racing Championship | Runs | 100% / 100% |  |
| Ms. Pac-Man: Maze Madness | Playable | 100% / 100% | Minor slowdowns. HW 0.9.2-dev: to the title ~100% |
| Mystical Ninja Starring Goemon | Playable | 100% / 100% | 0.9.0 glitches mostly gone; some audio stutter. HW 0.9.2-dev: into gameplay 83-100%; "Select Adventure Diary" ran at ~40%, ~84% in 0.9.3 |
| Nagano Winter Olympics '98 | Runs | 100% / 100% |  |
| Namco Museum 64 | Playable | 100% / 100% | Closing the game could hang the app; fixed in 0.9.5 (HW) |
| NASCAR 2000 | Runs | 100% / 100% |  |
| NASCAR 99 | Runs | 100% / 100% |  |
| NBA Courtside 2 - Featuring Kobe Bryant | Runs | 100% / 100% |  |
| NBA Hangtime | Runs | 100% / 100% |  |
| NBA in the Zone 2000 | Playable | 100% / 100% | Black screen in game; fixed in 0.9.5 (HW) |
| NBA In the Zone '98 | Runs | 100% / 100% |  |
| NBA In the Zone '99 | Runs | 100% / 100% |  |
| NBA Jam 2000 | Runs | 100% / 100% |  |
| NBA Jam 99 | Runs | 100% / 100% |  |
| NBA Live 2000 | Runs | 100% / 100% |  |
| NBA Live 99 | Runs | 100% / 100% |  |
| NBA Showtime - NBA on NBC | Runs | 100% / 100% |  |
| New Tetris, The | Runs | 100% / 100% |  |
| NFL Blitz | Runs | 100% / 100% |  |
| NFL Blitz 2000 | Runs | 100% / 100% |  |
| NFL Blitz 2001 | Runs | 100% / 100% |  |
| NFL Blitz - Special Edition | Runs | 100% / 100% |  |
| NFL Quarterback Club 2000 | Runs | 100% / 100% |  |
| NFL Quarterback Club 2001 | Runs | 100% / 100% |  |
| NFL Quarterback Club 98 | Runs | 100% / 100% |  |
| NHL 99 | Runs | 100% / 100% |  |
| NHL Blades of Steel '99 | Runs | 100% / 100% |  |
| NHL Breakaway 98 | Runs | 100% / 100% |  |
| NHL Breakaway 99 | Runs | 100% / 100% |  |
| Nightmare Creatures | Runs | 100% / 100% |  |
| Nuclear Strike 64 | Runs | 100% / 90% |  |
| Off Road Challenge | Runs | 100% / 100% |  |
| Ogre Battle 64: Person of Lordly Caliber | Playable | 100% / 100% | Mostly fine, sometimes drops to ~9 fps (forum, 0.9.3). The ATLUS and Quest logos flickered white (black every other frame: one of the game's two 640x480 frame buffers found no memory); fixed in 0.9.4, steady on HW. HW 0.9.4: plays well; no drops seen from the intro story to the first scenes |
| Olympic Hockey Nagano '98 | Runs | 100% / 100% |  |
| Paper Mario | Playable | 100% / 100% | ~100%; audio stutter on room change (adaptive audio queue added in 0.9.2-dev, compile stalls remain). Europe version: full speed (50 VI/s) with its own shipped compile list (0.9.3) |
| Paper Mario: TTYD64 (ROM hack) | Issues | 100% / 100% | Crash when checking the bush with the hammer (report, 0.9.1; Luma dump: the 3DS kernel itself, on the video thread's core during a timed wait). HW 0.9.2-dev: boot to Goomba Village 90-100% (bush not reached yet). Characters were drawn white (a two-cycle combiner lost its texture product); fixed, HW-checked in the opening scene. 0.9.2: full speed (forum) |
| Paperboy | Runs | 100% / 100% |  |
| Penny Racers | Runs | 100% / 100% |  |
| Perfect Dark | Runs | 100% / 100% |  |
| PGA European Tour | Runs | 100% / 100% |  |
| Pilotwings 64 | Playable | 100% / 100% | 98-99.6%; Class B rocket pack mission 2: snow made the whole screen flash in 0.9.1. 0.9.2: one water spot drew an ocean tile above the water; fixed in 0.9.3 (not seen on the 3DS yet). Class B snow: gone in 0.9.2 (forum) |
| Pokemon Puzzle League | Playable | 100% / 100% | Near perfect in game, stutter in menus. HW 0.9.2-dev: menus/Puzzle Village ~100%. HW 0.9.3: boot and intro 93-100% (was ~88%). 0.9.2: some visual issues, not known where (forum; open). 0.9.3: the title screen matches PC. 0.9.4: the blue tube frame around the playfield and the score panels were missing in matches; fixed (HW) |
| Pokemon Snap | ? | 100% / 100% | German version: report of the Circle Pad not moving the camera. In the first ride the game waits for you to hold Z (L on the 3DS by default) and take a photo before the stick moves the view; after that the stick turns the camera (checked from a saved ride) |
| Pokemon Stadium | Playable | 100% / 100% | The "Select entry Pokemon" screen flickered a lot; fixed in 0.9.3. The German (PAL) version showed a black screen after the title while the music played (its taller PAL frames did not fit in the memory left for drawing them); fixed in 0.9.4, menus and battles checked on HW |
| Pokemon Stadium 2 | Playable | 100% / 100% | Graphics glitches with frameskip on Auto; looks and runs fine with frameskip off (forum; open). Blue menu panels were gray; fixed in 0.9.3 |
| Polaris SnoCross | Runs | 100% / 100% |  |
| Power Rangers - Lightspeed Rescue | Runs | 100% / 100% |  |
| Powerpuff Girls, The - Chemical X-Traction | Runs | 100% / 100% |  |
| Quake 64 | Runs | 100% / 100% |  |
| Quake II | Runs | 100% / 100% |  |
| Quest 64 | Runs | 100% / 100% |  |
| Rally Challenge 2000 | Runs | 100% / 100% |  |
| Rampage 2 - Universal Tour | Runs | 100% / 100% |  |
| Rampage - World Tour | Runs | 100% / 100% |  |
| Rat Attack! | Good | 100% / 99% | 0.9.1 ~20% speed. HW 0.9.2-dev: menus and first level ~100% (boot 77%) |
| Rayman 2: The Great Escape | Playable | 100% / 100% | Froze after ~5 min (music continues; forum): with threaded video the game rewrote a display list before the video thread had read it; its display lists run on the CPU thread now. HW playtest: froze right after choosing a save slot: audio tasks on the second core were reported done up to 1/4 VI late and the game then built display lists that call themselves without end; now the CPU waits for an audio task after 1/16 VI. HW 0.9.2-dev: plays past the slot select; gameplay 60-90%. HW 0.9.2: a save state made with a 0.9.2-dev playtest build loaded to music and a blank blue screen (likely that old state; states saved with 0.9.2 to be checked) |
| Razor Freestyle Scooter | Runs | 100% / 98% |  |
| Re-Volt | Runs | 100% / 100% |  |
| Ready 2 Rumble Boxing | Runs | 100% / 100% |  |
| Ready 2 Rumble Boxing - Round 2 | Runs | 100% / 100% |  |
| Resident Evil 2 | Runs | 100% / 100% |  |
| Ridge Racer 64 | Perfect | 100% / 100% | Near perfect |
| Road Rash 64 | Runs | 100% / 100% |  |
| Roadsters Trophy | Runs | 100% / 100% |  |
| Robotron 64 | Runs | 100% / 100% |  |
| Rocket: Robot on Wheels | Playable | 100% / 100% | Drops here and there (forum, 0.9.1); black screen after loading a state (fixed: default scissor). HW 0.9.2-dev: 59.7 VI/s (min 54) |
| Rockman DASH (Mega Man 64) | Playable | 100% / 100% | HW 0.9.3: ~60 VI/s in the scenes checked |
| Rugrats in Paris - The Movie | Runs | 100% / 100% |  |
| Rugrats - Scavenger Hunt | Runs | 100% / 100% |  |
| Rush 2 - Extreme Racing USA | Runs | 100% / 100% |  |
| S.C.A.R.S. | Playable | 100% / 100% | Needed frameskip 2 (forum, 0.9.1). Hung the console on HW (a new 1.25 MB depth buffer every frame until memory ran out; fixed). HW 0.9.2-dev: 59.8 VI/s |
| San Francisco Rush 2049 | Runs | 100% / 100% |  |
| San Francisco Rush - Extreme Racing | Runs | 100% / 100% |  |
| Scooby-Doo! - Classic Creep Capers | Runs | 100% / 100% |  |
| Shadow Man | Playable | 100% / 100% | 3D drawn broken (stretched or missing geometry); fixed in 0.9.5 (HW) |
| Shadowgate 64 - Trials Of The Four Towers | Runs | 100% / 100% |  |
| Smash Remix (ROM hack) | Playable | - | Battles full speed. All-Star with Terry crashes at GAME SET: the same on the PC core (not ctr64). Switching characters very fast with R can freeze (the game rewrites graphics data the video thread is still drawing; avoidable). 0.9.2: close to full speed, drops when a lot is going on (forum) |
| Snowboard Kids | Runs | 100% / 100% |  |
| Snowboard Kids 2 | Perfect | 100% / 100% | Near perfect |
| South Park | Playable | 100% / 100% | 3D drawn broken (stretched or missing geometry); fixed in 0.9.5 (HW) |
| South Park - Chef's Luv Shack | Runs | 100% / 100% |  |
| South Park Rally | Runs | 100% / 100% |  |
| Space Invaders | Playable | 100% / 88% | Minor stutter. HW 0.9.2-dev: 100% |
| Space Station Silicon Valley | Runs | 100% / 100% |  |
| Spider-Man | Runs | 100% / 100% |  |
| Star Fox 64 | Playable | 100% / 100% | ~99.5%. 0.9.2 could hang on a black screen at boot (it loads data into a frame buffer the video thread was still to clear) and ran without anti-aliasing (garbage strips at the picture's edges); both fixed in 0.9.3: HW intro and demo 100% with anti-aliasing, no strips |
| Star Soldier: Vanishing Earth | Perfect | 100% / 100% | Near perfect |
| Star Wars Episode I - Battle for Naboo | Runs | 79% / 78% |  |
| Star Wars Episode I: Racer | Playable | 100% / 100% | Almost perfect in game, stutter in menus. HW 0.9.2-dev: title 95-100%, but name entry was 15-20% (its 480-line menus at 2x needed 8 MB, rendered outside VRAM); fixed: such a game drops anti-aliasing to 1x; now 100% through title/menus/name entry |
| Star Wars - Rogue Squadron | Runs | 100% / 100% |  |
| Star Wars - Shadows of the Empire | Runs | 100% / 100% |  |
| StarCraft 64 | Playable | 100% / 100% | Flashing glitched frames in game; fixed in 0.9.5 (HW) |
| Starshot - Space Circus Fever | Runs | 100% / 100% |  |
| Stunt Racer 64 | Playable | 100% / 100% | One report of a crash on a New 3DS; another player runs it at 57-59 fps. HW 0.9.4: boots to the menus without problems |
| Super Bowling | Runs | 100% / 100% |  |
| Super Mario 64 | Perfect | 100% / 100% | ~99.5-99.9%. Europe version: full speed (50 VI/s) with its own shipped compile list (0.9.3) |
| Super Smash Bros. | Playable | 100% / 100% | 97.5-99.9% |
| Supercross 2000 | Runs | 100% / 100% |  |
| Superman | Runs | 100% / 100% |  |
| Tetrisphere | Runs | 100% / 100% |  |
| Tigger's Honey Hunt | Runs | 100% / 89% |  |
| Tom and Jerry in Fists of Furry | Runs | 100% / 91% |  |
| Tom Clancy's Rainbow Six | Runs | 100% / 100% |  |
| Tonic Trouble | Runs | 100% / 98% |  |
| Tony Hawk's Pro Skater | Runs | 100% / 100% |  |
| Tony Hawk's Pro Skater 2 | Runs | 100% / 100% |  |
| Tony Hawk's Pro Skater 3 | Runs | 100% / 100% |  |
| Top Gear Hyper Bike | Runs | 100% / 100% |  |
| Top Gear Overdrive | Runs | 100% / 100% |  |
| Top Gear Rally | Runs | 100% / 100% |  |
| Top Gear Rally 2 | Runs | 100% / 100% |  |
| Toy Story 2 - Buzz Lightyear to the Rescue! | Runs | 100% / 100% |  |
| Transformers - Beast Wars Transmetal | Runs | 100% / 100% |  |
| Triple Play 2000 | Runs | 100% / 100% |  |
| Tsumi to Batsu - Hoshi no Keishousha | Runs | 100% / 100% |  |
| Turok 2: Seeds of Evil, Turok 3: Shadow of Oblivion | Playable | 100% / 100% | 3D drawn broken (stretched or missing geometry); fixed in 0.9.5 (HW) |
| Turok - Dinosaur Hunter | Runs | 100% / 100% |  |
| Turok - Rage Wars | Runs | 100% / 100% |  |
| Twisted Edge Extreme Snowboarding | Runs | 100% / 100% |  |
| V-Rally Edition 99 (Europe) | Issues | 100% / 100% | Doesn't start, ~10 fps. HW 0.9.2-dev: boots now; language/intro/menus at full speed (50 VI/s: a PAL game, so 83% of 60) |
| Viewpoint 2064 (prototype) | Playable | 100% / 100% | Almost perfect in game. HW 0.9.2-dev: to the first stage 100% |
| Vigilante 8 | Runs | 100% / 100% |  |
| Vigilante 8 - 2nd Offense | Runs | 100% / 100% |  |
| Virtual Chess 64 | Runs | 100% / 100% |  |
| Virtual Pool 64 | Runs | 100% / 100% |  |
| Waialae Country Club - True Golf Classics | Runs | 100% / 100% |  |
| War Gods | Runs | 100% / 100% |  |
| Wave Race 64 | Perfect | 100% / 100% | 0.9.1: stutters, ~70% in game. Its GLideN64 game settings copy every frame to N64 memory in sync mode, so each frame waited ~9 ms for the GPU; 0.9.2-dev uses the double-buffered copy for it (the same picture, no wait). HW 0.9.2-dev: race (Dolphin Park) 100% |
| Wayne Gretzky's 3D Hockey | Runs | 100% / 100% |  |
| Wayne Gretzky's 3D Hockey '98 | Runs | 100% / 100% |  |
| WCW Backstage Assault | Runs | 100% / 100% |  |
| WCW Mayhem | Runs | 100% / 100% |  |
| WCW Nitro | Runs | 100% / 100% |  |
| WCW-nWo Revenge | Runs | 100% / 100% |  |
| WCW vs. nWo - World Tour | Runs | 100% / 100% |  |
| Wetrix | Runs | 100% / 100% |  |
| Wheel of Fortune | Runs | 100% / 100% |  |
| WinBack - Covert Operations | Runs | 100% / 100% |  |
| WipeOut 64 | Playable | 100% / 100% | Near perfect. 0.9.2: very good, a little stuttering (forum). Menu backgrounds were missing (drawn exactly on the far plane); fixed in 0.9.3 |
| World Cup 98 | Runs | 100% / 100% |  |
| World Driver Championship | Playable | 100% / 100% | Did not boot before 0.9.3 (its graphics code waits for the CPU in the middle of a frame, which the video thread could not answer); fixed in 0.9.3. 0.9.4: the cars looked silver/chrome (reflections at full strength); they now show their paint (HW) |
| Worms - Armageddon | Runs | 100% / 100% |  |
| WWF Attitude | Runs | 100% / 100% |  |
| WWF No Mercy | Playable | 100% / 100% | Boots, THQ/WWF intro looks fine (not played far) |
| WWF - War Zone | Runs | 100% / 100% |  |
| WWF WrestleMania 2000 | Runs | 100% / 100% |  |
| Xena Warrior Princess - The Talisman of Fate | Runs | 100% / 100% |  |
| Yoshi's Story | Playable | 100% / 100% | 0.9.1: major graphics glitches; ~70% while moving. Its three scrolling backgrounds are 336-pixel images drawn past their edge; drawn as one piece they must wrap at 336, which the 3DS GPU cannot (half the background black or repeated, the big foreground tree missing). 0.9.2-dev draws them in strips as the N64 does. HW 0.9.2: background right, but moving forward while jumping dropped to about 34-50 fps. HW 0.9.3: the backgrounds are drawn in one piece again (cut where they wrap) and their scrolling no longer reloads them: 59.6 fps average, 55.7 at the lowest while moving and jumping. 0.9.2: the major glitches are gone, still leans on frame skipping (forum) |

## Old 3DS

- CIA on Old 3DS 11.17 / Luma 13.5: fails to start, no core.log or crash.txt (report, 0.9.1).
  The Luma dump showed the HOME Menu itself crashing: the CIA asked for the 96 MB memory mode,
  which leaves the HOME Menu too little memory. 0.9.2 uses the 80 MB mode retail games use, with
  less memory use to fit. Not yet confirmed on an Old 3DS.
- 0.9.2 with the 80 MB mode: some Old 3DS consoles still show a black screen at start (reports; open).
- 0.9.2 could stop at start with error D8E007FD when the recompiler checked which cores it may
  use (it asked about four cores; the Old 3DS has two); fixed in 0.9.3, not yet confirmed on an Old 3DS.
- ROMs are streamed from SD in 64 KB pages unless one fits with 12 MB of heap to spare.

### Old 3DS speed (0.9.5)

18 games measured on a New 3DS running the way an Old 3DS does (268 MHz, no L2 cache, one core for
the game, 80 MB), December 7: all 18 ran without a crash or running out of memory, including
the big ROMs (Resident Evil 2, Conker) and Expansion Pak games. The Old 3DS is about four to six
times slower: most 3D games run at a quarter to a third of their New 3DS frame rate. Game frames
per second while playing:

| Game | Old 3DS | New 3DS |
|---|---|---|
| Yoshi's Story | 21.4 | 56.1 |
| F-Zero X | 18.2 | 59.7 |
| StarCraft 64 | 17.3 | 37.0 |
| Star Fox 64 | 11.6 | 29.9 |
| Kirby 64: The Crystal Shards | 11.4 | 15.7 |
| Super Smash Bros. | 11.2 | 39.7 |
| Super Mario 64 | 10.7 | 29.9 |
| Banjo-Kazooie | 8.4 | 34.8 |
| Conker's Bad Fur Day | 8.1 | 30.2 |
| The Legend of Zelda: Ocarina of Time | 7.9 | 19.5 |
| Mario Party 2 | 5.5 | 22.2 |
| Pokemon Snap | 5.3 | 16.9 |
| Turok 2: Seeds of Evil | 5.2 | 19.2 |
| Resident Evil 2 | 4.0 | 14.5 |
| Star Wars Episode I: Battle for Naboo | 3.5 | 21.9 |
| Madden NFL 2000 | 3.3 | 15.1 |
| Donkey Kong 64 (DK TV demo) | 3.2 | 19.6 |
| Perfect Dark | 2.9 | 10.2 |
