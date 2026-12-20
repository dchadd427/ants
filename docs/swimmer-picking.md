# Swimmer selection and Build Bridge (#506)

The HUD used the standing ant's pick box even while the ant was swimming.
That box reached 32 world pixels above the anchor, including the center of
the water tile in the previous row. An own-ant hit resolves to Select before
the HUD checks for a valid special target. The click therefore never sent
Build Bridge.

The camera converts the pointer to world pixels once. For swimming ants,
both HUD pickers now use the 3D bracket dimensions, a 16-pixel half extent
centered 3 pixels above the ant. The vertical interval is [-19, 13) relative
to the anchor. In 3D the HUD uses the last drawn water anchor so the box
follows smoothing and shoreline offsets. It falls back to the snapshot
when the renderer has no anchor. At 2× zoom the previous box intercepted 26 extra screen
pixels above the brackets. Land and Combat pick boxes retain their existing
sizes and overlap rules.

In `test_pointer_model`, `test_swimmer_pick_bounds` checks the edges at 1×
and 2×, selects the Swimmer, compares the water cursor before and after
arming the ability, and checks the order's unit and destination. For a
visual check, select a stationary Swimmer in open water and arm Build
Bridge. Move up from the top bracket into the next water tile. The cursor
should change from Select to Target and a click should build there.
