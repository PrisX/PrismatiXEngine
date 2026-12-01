# Review findings 22-30: copies, or-as-value, parameters and arguments,
# return values, names in any script, {nw} in the middle and {a=} with =.
default 好感度 = 0
default ＨＰ = 3
default player_name = "Haru"
default copied = ""
default nick = ""
default stock = 0

label flow_start:
    $ copied = player_name
    $ nick = copied or "Anon"
    $ 好感度 += 1
    e "Love [好感度], HP [ＨＰ]. Half{nw} more."
    e "{a=https://example.com/?a=1&b=2}site{/a}"
    call shop("axe", count=2)
    e "It cost [_return]."
    menu:
        "Again":
            e "Once more."
            call shop(count=1)
        "Look around":
            jump 公園
    jump shop

label shop(item="sword", count=1):
    $ stock = count
    e "Buying [count] [item]."
    if count > 1:
        jump discount
    return count * 10

label discount:
    e "A discount."
    return 5

label 公園:
    e "A park."
    jump ＥＸＴＲＡ

label ＥＸＴＲＡ:
    e "Extra."
    return
