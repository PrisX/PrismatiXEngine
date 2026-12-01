; Opening scenario of the fixture game.
*start|はじまり
[call storage=macro.ks]
[eval exp="sf.played = sf.played + 1"]
[eval exp="f.route = 0"]
[jump storage=prologue.ks target=*opening]
