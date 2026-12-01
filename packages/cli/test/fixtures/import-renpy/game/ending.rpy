label finale:
    $ count = 0
    while count < 3:
        $ count += 1
    if points >= 3:
        "A good ending."
    elif met_taro and not persistent.seen_end:
        "A friendly ending."
    else:
        "A quiet ending."
    $ persistent.seen_end = True
    $ renpy.notify("The end")
    python:
        import random
        roll = random.randint(1, 6)
    show screen credits_overlay
    stop music fadeout 2.0
    window hide
    pause
    window show
    "{rb}終{/rb}{rt}おわ{/rt}り"
    return

screen credits_overlay():
    text "Thanks"

transform wobble:
    xoffset 0
    linear 0.5 xoffset 10
