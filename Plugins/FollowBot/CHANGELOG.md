# Changelog

## 1.0.9

- Portals: the bot no longer believes it is through when its click missed the portal. Only a change of the area counts, and without one it tries again.
- Portals, stairs, loot and stash: the bot clicks once the character has stood still for a moment, so the click lands on the object and not beside it.
- With the camera zoomed far out, the bot no longer runs past the place it walks to.
- The decision log says whether the game had highlighted the portal at the click, and from where to where the character moved during it.

## 1.0.8

- Loot: an item behind a wall no longer makes the bot run back and forth without end, and one item it cannot reach no longer makes it skip the others.
- Following: a leader the bot cannot walk to no longer holds up everything else. With the automatic leader, another player who comes into range no longer sends the bot through a portal.
- Your own input: the bot no longer takes the mouse back while you hold a button or a key, also one you held before Start.
- Stash: items for a tab that does not exist go into the tab you left open, never into the last tab the bot opened. After a pause the bot never Ctrl+clicks your items into another window you opened.
- Stash: "Stash now" pressed twice runs once, a pause in the middle of a run is resumed, and the trip back to the map survives a slow loading screen.
- Slow cursor speeds: pickups are counted, and other plugins no longer take the mouse in the middle of a click.
- Skills: "Skip while its effect is running" works for flasks (needs POEFixer 426).
- Getting unstuck works in every walking direction, small hitches solved earlier no longer add up, and sprint starts on long straight stretches.
- Travel: touching the mouse uses up no try, and Stop and Start tries a failed portal or transition again.
- Death: the bot waits when the game says to wait for the map owner.
- The emergency /exit is finished once it has begun, or tried again.
- Long tab, leader, character and profile names work in every alphabet, and the profile of your character stays in use through loading screens.
- Hotkeys no longer fire while you type in the POEFixer menu or confirm them.
- A settings file that cannot be read for a moment is no longer replaced by the defaults.
- Stopped, the plugin no longer scans the inventories or watches the mouse and keyboard. The option "Keep last goal", which had no effect, is gone.

## 1.0.7

- Repairs what broke with Path of Exile 2 1.0, and several functions that never worked.
- Please note: stashing by itself in town and the hideout works for the first time, and it is on by default. From 40 used backpack cells the bot empties the backpack into your stash. Mark the cells that must stay as protected on the Stash tab, or switch off "In town and hideout when the backpack fills".
- A dead character respawns even when a panel is open or falsely reported as open. The bot sends no Esc while you are dead.
- "A panel is open" no longer holds the bot when nothing is open: a grid counts only while the game itself shows a panel. If an Esc of the bot closes nothing, the report is ignored; if it opened the game menu, the bot closes the menu again.
- The bot recognises the game menu of 1.0, and it waits while the Atlas, the world map, the passive tree, a shop, an exchange or a chest that shows its items is open.
- The death screen has one respawn button, and the bot now reads what it says. New option "Also respawn in town or the hideout" replaces the two old ones. In a party it waits while the button is greyed, and it keeps trying slowly instead of giving up.
- The emergency exit works while a panel is open.
- The decision log names what holds the bot.
- Portals: map device portals, portals with a skin and the Divine hideout's portals are recognised, and the kind of a portal is read correctly.
- Stairs, ladders and lifts inside one area are taken when the leader used them in sight, and arriving on the other side counts as arrived.
- A leader who takes a waypoint next to an open portal is no longer followed through that portal.
- "Area transitions" and "Boss arenas" are one switch now, because the game marks most arena entrances as ordinary transitions. "Area transitions" decides for both: a "Boss arenas" switch you had turned off no longer keeps the bot out.
- In narrow passages the bot no longer blocks its own way for 20 seconds, so it opens doors soon.
- A leader's name with a space or @ around it is found.
- The backpack is read while the inventory is closed: "backpack full", stashing by itself and the trip out of a map work now.
- The way back from a stash trip uses the map device's portals.
- An item on the cursor really stops the bot before it clicks in the stash.
- Sevira's Signets count as Fragments. Names of unique items in your lists are English.
- Aggressive mode attacks any enemy in the combat radius, also one far from the leader.
- Monsters that still hide underground do not block looting and sprinting.
- A twitch of the mouse no longer pauses the bot, and slow movement does. The Pause key is recognised.
- Charms are gone from flask rules: the game uses them by itself.
- The instructions for the Move key were wrong: "Move only" is chosen in a slot of the skill bar, and the bot needs that slot's key. When the key does not move the character, the bot says so.

## 1.0.6

- Built with the current plugin SDK headers (desktop 398: Path of Exile 2 1.0). Nothing changes in what the plugin does.

## 1.0.5

- Built with the current plugin SDK headers (desktop 396: the Well of Souls offers; desktop 395: merchant tab listings and item granted skills). Nothing changes in what the plugin does.

## 1.0.4

- Buff names saved with the old "_79" ending keep matching after POEFixer 376 shows plain buff ids.

## 1.0.3

- Built with the current plugin SDK: a controller that is not XInput reports no port (-1) even when ready.

## 1.0.2

- Follows the program language (ten languages).
- The decision log's Copy button copies the English text, as the log file holds it, so a bug report reads the same in every language.
- Works in every game language: with POEFixer 371 or newer, ground loot is priced by what the item is, not by the name your client shows, so the value rules work with any client language (and two items that share one translated name get their own prices).
- The decision log's filter also finds a line by its English words, as the log file and the Copy button show it.
- Rules made with Add or Duplicate and profiles made with New or Duplicate keep their names in the program language: switching the language no longer leaves them in the language they were made in.
- The "Find UI by control name" match list fits its longest translated choice.
- Texts that name a button or hotkey use its label exactly (Russian, Japanese, Korean and Spanish); Traditional Chinese uses the game's word for a portal (時空之門), Japanese the game's word for a town portal (タウンポータル).
- UI dumps and "Find UI" results cut a long game text between characters, never inside one.
- An item POEFixer could not price by what it is yet (its item data still downloading) is priced again a second later, instead of keeping the price of its name for the rest of the area.
- A renamed profile with a long Cyrillic or Thai name is cut between letters, never inside one.

## 1.0.1

- Works with the separate menu window (POEFixer 366): the host hands the plugin the right drawing context for its settings tab and for its overlay.

## 1.0.0

- First version: a follower character that keeps up with a leader you name, walking smart paths around walls instead of straight into them.
- Smooth following: it starts walking when the leader is far enough away and stops close to him, without jittering on every small step; it can aim ahead of a moving leader and keep its own place when several followers run together.
- Gets itself unstuck: plans around the blocked spot, side-steps, opens doors, walks back a little, dodges and tries escape directions before it gives up for a moment.
- Follows the leader through area transitions, portals (player, town, map device, map return) and boss arena entrances: it never clicks before he has gone through, and uses another object of the same kind nearby when his is gone. Waypoint and checkpoint warps cannot be followed yet: it walks to where he was last seen and says why it waits.
- Respawns at the checkpoint through the death screen, counts deaths and stops at the limits you set.
- Picks up loot by kind (currency, quest items, gems, waystones, tablets, fragments, equipment by rarity, gold ...), by name lists and by value from the price service, only near the leader and away from enemies, and only when the backpack has room.
- Skill and flask rules: each rule presses your key when its conditions hold (enemies and their rarity, life / energy shield / mana, buffs and their stacks, the leader's life and buffs, skill readiness, moving or standing, distance to the leader), with passive, assist and aggressive combat and a leash around the leader.
- Stashes into your own or the guild stash in town and hideout, with tab routing by item kind, protected backpack cells and keep rules; optionally leaves the map through a portal to stash and comes back.
- Sprints on long, straight, quiet stretches when you set your Dodge / Sprint key.
- Safe by design: it only acts while the game itself is in front and the POEFixer menu is closed, pauses when you touch the mouse or keyboard, has start / stop, pause and hold-to-take-over hotkeys, and never leaves a key held.
- Several settings profiles, picked automatically for the character you play.
- Debug tools: an overlay of the planned path and targets, a status window, a decision log, entity and UI dumps, and "walk to the nearest stash / portal / transition" tests.
