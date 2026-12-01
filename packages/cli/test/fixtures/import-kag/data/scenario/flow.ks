; Review findings 22-30: a copy, or as a value, [l] before [else], text
; right after [l], [s] whose links all have cond=, and a full-width label.
*flow|流れ
[eval exp="f.s = 'abc'"]
[eval exp="f.t = f.s"]
[eval exp="f.u = f.s || 'def'"]
Intro.[p]
[if exp="f.t == 'abc'"]
A[l]
[else]
B[p]
[endif]
C[l]D[p]
[link target=*ＥＮＤ exp="f.k = 1" cond="f.k > 0"]Go[endlink]
[link target=*flow cond="f.k == 0"]Again[endlink]
[s]
*ＥＮＤ
The end of flow.[p]
[jump target=*ＥＮＤ]
