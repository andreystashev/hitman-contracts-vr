# Controller controls

The names below use the Meta Touch layout. OpenXR controller profiles map their corresponding buttons to the same actions; controllers with different layouts may need their runtime's binding editor. These are the Review Version defaults. Weapon transfers, dropping, and item/body grabbing remain experimental and may require the game's native inventory/action flow in some situations.

With the default Index Controller bindings, **X** means **left A**, **Y** means
**left B**, and the guide's **A/B** mean **right A/B**. Custom SteamVR bindings
can change these mappings; this does not imply hardware acceptance on every headset.

## During gameplay

| Input | Action |
| --- | --- |
| Left stick | Move relative to the direction you are looking. |
| Left stick click | Toggle sprint. Crouching or beginning a body drag cancels sprint. |
| Right stick | Turn. |
| Hold right stick click | Recenter the view (about 650 ms). |
| Right trigger | Fire the right-hand firearm or use the held weapon. |
| Left trigger | Fire the left-hand firearm. |
| A / X | Start reloading the right / left firearm respectively. For supported weapons, this ejects the magazine or opens the action for physical reloading. |
| B tap | Toggle sneak posture. |
| B hold | Crouch (about 450 ms); press B again to clear the posture. |
| Y hold | Open actions beside the left hand. Use the stick vertically to select an action. Release Y to perform the selected world action or close the inventory. |
| Grip near a weapon or item | Point at it with the hand that should take it. The original HUD shows the item name and the weapon icon beside the target. Release Grip gently above a surface to set it down, or release during a swing to throw it. |
| Grip beside the head | Use the holster on that side. With a weapon in hand, bring it slightly below and behind the temple, pause briefly, and release Grip. Press Grip there with an empty hand to draw it. |
| Hold left grip near a right-held long gun's fore-end | Support the weapon with the second hand. Release to stop supporting it. |
| Hold Grip while pointing at a hand or foot | Grab the nearest available limb from standing. Hold both grips to pull two limbs, and release either grip to let go with that hand. Movement stays at walking speed while you drag. Use the action menu to change clothes. |
| Menu | Open the game's standard pause menu. |

The Meta system button retains its normal runtime function.

After pressing **A** or **X**, use the free hand to take ammunition from that side of
the body. Grab anywhere in the area beside the visible spare. Bring a
detachable magazine near the receiver until the guide catches it, then
release Grip to slide it into place. Operate the
slide, bolt, pump or loading action when the weapon requires it. Free one hand
before reloading while dual wielding.

For button reloads, turn off **Physical reload** under **Options > VR Settings**. Press **A** to reload the right-hand weapon or **X** to reload the left-hand weapon.

## Sniper scopes and binoculars

Bring the **trigger controller** of a sniper rifle close to the headset to enter its native scope view. Lower the weapon or press **A** to leave the scope. The support grip alone does not determine whether you are looking through the scope.

While using optics, move the **right stick up/down** to change zoom. **B** or **Menu** exits the optics. Binocular viewing follows the headset direction.

Crosshair markers are optional and are separate from the sniper scope. The release has Crosshair disabled by default.

## Actions, map and briefing

When a nearby action is available, the wrist HUD shows **Y** beside its name.
Tap and release **Y** to perform that action. Hold **Y** to open the full
action list at your left hand, move the stick to choose a row, and release
**Y** to confirm. At a door, the prompt shows **Open door** or **Close door**.
Crouching puts **Look through keyhole** first when the door offers that action.
With no nearby action,
the highlight starts on **Cancel**. **Inventory** is at the top of the list.
**Map** and **Mission briefing** are below **Cancel**.

The original health indicator stays at the left hand. Each weapon shows
its own icon and ammo count beside the hand holding it.

While the wrist panel is pending or unavailable, the original on-screen action
list remains visible. Selection and release-to-commit continue to use the native list.

| Map input | Action |
| --- | --- |
| Left stick | Pan the map. |
| Right stick | Select map buttons. |
| A | Activate the selected button, including Map/floor selection. |
| Right trigger / left trigger | Zoom in / out. |
| Either stick in a floor or legend submenu | Select an entry. |
| B / Menu | Return from a submenu; close the map from its root. |

## Menus and inventory

Hold **Y** and highlight **Inventory** with a vertical stick motion. The 3D item
carousel follows the left hand while the world keeps running. The selected
firearm shows its name and cartridges. Move the
**right stick left or right** to rotate it. Press **Grip** on the hand that should
take the selected weapon. Release **Y** to close the carousel and the
action list. A stock pistol pair becomes two independent inventory entries.
The single sawn-off can be held alongside a pistol. Other long weapons use
the right grip and the game's normal equip animation with the other hand free. The desktop inventory remains available through the game's
native controls.

| Input | Action |
| --- | --- |
| Either stick | Select entries in native menus, including nested load/save screens. |
| A / right trigger | Confirm. |
| B / Menu | Go back through the current submenu. |
| X / Y in native menus | Next / previous tab. |
| Sticks in inventory | Select an item. |
| A / right trigger in inventory | Equip/confirm. |
| B / Menu / right stick click in the desktop inventory | Close the desktop inventory. |

If the game loses desktop focus, a controller action can focus it. Release that input and press again to perform the action.

Keyboard fallbacks: **F7** recenters the view; **F9** toggles VR output while the game is focused.
