# A panel részletei

A `hub.board` haladó felhasználóknak szól: a hub áramköri paneljét írja le — milyen alkatrészek vannak rajta, és melyik lábakat használják.

A leghasznosabb értékek azt mondják meg, hogy egy alkatrész megvan-e a hubodon:

```python
import hub

if hub.board.HAS_AUDIO:
    hub.audio.beep(880, 100)
print(hub.board.BOARD_NAME, hub.board.BOARD_VERSION)
```

A lábértékek közvetlenül átadhatók a `machine.Pin`-nek. A `-1` érték azt jelenti: „nincs ezen a panelen”.

A teljes lista a [referenciában](doc:api:hub.board) található.
