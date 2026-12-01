# The fixture story's main script.
define e = Character("Emi", color="#c8ffc8", image="emi")
define n = Character(None, kind=nvl)
define t = Character("Taro", who_color="#88aaff", what_prefix="“", what_suffix="”")
define k = Character("Kai", image="kai")
define flashback = Dissolve(1.5)
define rainfall = ImageDissolve("images/rain rule.png", 1.0)
define audio.theme = "music/theme.ogg"
define luck = renpy.random.randint(1, 3)
default points = 0
default met_taro = False
default persistent.seen_end = False
default name = "Emi"

label start:
    scene bg room with fade
    play music theme fadein 1.0
    show emi happy at left with dissolve
    e "Welcome to the {b}fixture{/b} room, [name]."
    e sad "It rains {w=0.5}again.{w} Shall we go?"
    "{color=#f00}Red{/color} {size=+10}words{/size} and 【漢字｜かんじ】."
    t "Hello there."
    $ points += 2
    $ met_taro = True
    menu:
        "Where to?"
        "The park" if points > 1:
            $ points = points + 1
            jump park
        "Stay home":
            e "Fine."
    call chores
    jump finale

label chores:
    n "A page of novel text."
    extend " It goes on{nw}"
    nvl clear
    n """Another page.

    And a second paragraph."""
    return

label park:
    scene bg park with wipeleft
    play sound "sfx/door.ogg"
    voice "voice/e001.ogg"
    e "The park is quiet."
    show cg sky
    with flashback
    hide emi with moveoutright
    show emi angry
    pause 1.0
    with rainfall
    jump .after
label .after:
    jump finale
