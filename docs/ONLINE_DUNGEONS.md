# Online in the dungeons: plan (2026-12-23)

The partner and the chests are built (branch `party`), Flotsam too (branch `pc-online`). It follows docs/ONLINE.md: other people's looks, made-up names and set data only, never typed text, and everything also works, emptier,
without a connection. Floors are laid out at random for each player, so two players are never on the same floor: these features pass things from
one player's floor to another's, not live play together.

## 1. Fallen adventurers' chests

- **Leaving one:** when the player dies (`IsRunDeadEvent`, dng_main.cpp) the game picks one item of the bag at random and sends dungeon, floor, item number,
  count and the made-up name. The player loses nothing.
- **Mostly plain items:** things to use, eat, throw and make things from, one of each. **A small chance of something rare** (the user's decision; 1 in 20 to start with): a
  weapon or a piece of clothing the player had, new and at its first level, without what was built into it. Never key or story items, Ridepod parts, badges, photos or coins.
  The finder's game makes the roll, so nobody can send only rare ones, and passes over a weapon far stronger than the finder's own.
  Both ends check: the hub refuses numbers outside its list, the game looks the item up again before it makes a chest.
- **Finding one:** entering a floor asks the hub once for its chests. At most two, not the player's own, none opened before. The game's own
  `CTreasureBoxManager::PutTreasureBox` puts it where the floor has room (`CheckArea`, 24 slots, the floor's own first), so opening, the map mark and the bag's limits are the
  game's. The name stands over it, as in town.
- **Hub:** a request over HTTP or a short connection, no plaza. Keeps the newest 30 a floor for 14 days: numbers, a name and a date, nothing of whose. A few a day from
  one connection.
- **Medals and saves:** an opened chest gives an ordinary item, so saves stay the game's. Not on boss floors, in events, or in Spheda.
- **To find out:** the item kinds that count as plain; whether a chest beside the floor's own upsets its medal or its count of boxes.

### Built so far (2026-12-23, run on the Thor with test saves and a hub on the PC)

- `port/src/fallen_chests.cpp` and `server/hub/chests.py`; messages in `server/hub/PROTOCOL.md`. One short connection for each question, over the towns' own link.
- **Changed from the plan:** the hub does not know which items are allowed, only that the numbers are small; the finder's game decides. A chest carries a plain item and perhaps a rare one, and the
  finder's game rolls for the rare one from the chest's number and a number of the device's own, so going in and out does not roll again.
- **Plain:** georama materials, recovery, throwing and powders with `ITEM_ATTRIBUTE_TRUSH` (it means "may be thrown away", not rubbish) and not unique, and not what strengthens for good (Fruit of Eden, Level Up Powder, Potato Pie, Witch Parfait).
  **Rare:** weapons (not rods) and clothes. A weapon is passed over when its first parameter is more than 1.25 times that of the finder's in the same hand.
- **A fall** counts in `IsRunDeadEvent`'s branch, which Resurrection Powder never reaches; Max and Monica only. Told to the hub in the next dungeon if there was no time.
- **Found out:** nothing of a floor's medals counts boxes, only mimics. Boss floors have no box table, so a floor without the game's own boxes gets and takes none.
- `fallen-chests.txt` beside `config.json` holds the device's number and the last 30 chests that were the player's own or are opened. A file `fallen-chests-test` there, with
  a line `ITEM RARE` for each chest (two at most, at the player's feet), stands in for the hub; `fall` on its first line has the player fall.
- An older hub closes the connection and the floor stays as it is, so nothing breaks with one.
- **Seen on the Thor:** two chests from the hub placed on Rainbow Butterfly Wood 1, one opened (name over it, item got, remembered), a fall that left a chest, the player's own
  not offered again, 60 FPS, and the town's connection as before. Game Over there goes on with the same floor and the same boxes.
- **Chests must stay 60 apart:** `PickupCollision` gives each box the whole of the 128 places left, so many within 40 units of the player overrun the list and crash
  (seen with sixty in one place). It is the original's; the floor's own boxes are 60 apart too.
- Next: opening one with a full bag, a walk to a chest the hub sent, other dungeons. The live hub has the chests since 2026-12-23.

## 2. A partner in the dungeon

- **Who:** someone met in town, a player or a ghost. All of it is on the lower screen (the user's decision), apart from the game's own party of Max, Monica and the
  characters they recruit, which is never touched: in town a list of who is near, with ADD; in the dungeon the three kept, their energy, and CALL. They are kept in a
  file of the Thor's, never in a save. They play on; the partner is a copy that the game moves.
- **Calling:** a button on the lower screen, in play only. They come beside the player for 45 seconds, follow, and fight what the player has locked on to (`target_no`),
  or stay close with no target. Nothing hurts them.
- **Energy:** their own, not the player's ABS. Each attack uses some. At none they leave and rest until the next floor, so the next partner is called.
- **Fighting:** the look is a `Visitor`. A hit is a `CColPrim` with a damage row of the game's (`SetDamage`), against monsters only, see below for what a kill gives. Strength follows the player's own weapons, about a third of a hit, so that it helps and does not play the game for them.
- **To find out, in this order:** a visitor's models fit in a dungeon's memory and picture table; the attack motions load beside the town's; frame rate with one in a
  fight (Standard, Turnip); a path round walls (the game's monsters have one; otherwise they reappear beside the player when left behind); what floors with a medal condition or a
  Max-only or Monica-only seal should do.

### Built so far (2026-12-23, compiled only: not run yet)

- `port/src/partner.cpp`: one partner with a battle body (`mainchr/`), the usual weapon of Max or Monica and their five blows, timed as the game's own scripts have them.
  Follows, runs when left behind, comes out beside the player again when lost or stuck; goes for what the player has locked on to, or else the nearest
  within 150 units. Moves by `MoveCheck` against the floor's own polygons, as the player does. Unseen in scenes and menus.
- A blow is a `CColPrim` with a row of its own: monsters only, 35% of the player's first weapon, no elements. It wears nobody's weapon and is no act of the player's for the
  floor's conditions (`partner::Hit`). **What it fells gives its experience to the player's first weapon** (changed from the plan: the last hit takes the experience,
  so a partner that took it would rob the player).
- The dungeon's texture table has the visitors' blocks too. A file `partner-test` in the run directory (`max` or `monica`) brings one, until the lower screen does.
- The list: `partner::Cards`, three at most, in `partners.txt` beside `config.json` (looks and made-up name, no account or address). In town the Party tab is
  the partners' page: who is within 550 units (`online::People`), ADD, REMOVE. In a dungeon Max's card has a PARTNERS button to the same page with CALL and SEND BACK.
- Energy instead of a fixed 45 seconds: 100, 1.1 a second and 3 a blow, so by the figures about 40 seconds of fighting or 90 of walking along. Full again on the next floor.
  One partner at a time; calling another sends the first away. Kept in memory only, so leaving the dungeon rests them too.
- Next: see it on the Thor: memory, frame rate, walls, looks, the page's layout, whether the energy feels right.

## 3. SirTobyGirl as Flotsam

- Met in the towns, as the person or their ghost, not in the dungeons (the user's decision), and added like anyone else.
- Called in a dungeon he looks and fights as Flotsam. Energy as for the others, but a throw costs more and does more.
- Fights with dynamite: Flotsam's motions are already loaded in town (`online_visitor.cpp`), and explosions are damage kind `DAMAGE_KIND_ITEM`. Harms monsters only.
- The hub gives the look only as it does now (`KEPT`), so nobody else can pose as them. Their ghost is only where they have walked: Palm Brinks so far.

**Built (2026-12-24, `partner.cpp`, `Visitor::Throw`).** From 100 away he lights a stick (`ignite`) and throws it (`item/dynamite.gltf`) at where the monster stands, so one that
walks off can be missed. It goes off there or at the first wall: the game's own explosion effect with size 0 (no harm of its own) and a `CColPrim` of the partner's kind, 28 wide,
against monsters only. A throw is 4 of the partner's blows in one (a third more than the player's weapon) and costs 11 energy instead of 3; one every 2.6 s. A full 100 is about seven.
Seen on the PC, headless: with energy held full, 11 of 12 throws hit and a Himarra of 55 life fell. `partner-test` takes `flotsam`.
Seen on the Thor (test app, 1398, 2026-12-24): follows, throws, three of four hit; loads in 33 to 54 ms. The user called him on their own Thor (1399): works. Not seen: other dungeons, bosses.

## Order

The user chose the partner before the chests (2026-12-23).

1. Chests: small, and gives dungeons life at once.
2. One partner that follows and does not fight, to settle memory and frame rate. Then fighting, energy, the three places.
3. Flotsam and dynamite, on top of the partner.

Each is tried with test saves and pretend players first, then with the Thor and the Pixel.
