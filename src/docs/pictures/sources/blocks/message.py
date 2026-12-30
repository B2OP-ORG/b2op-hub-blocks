import hub, lpf2

hub.net.send("go", 50)


@hub.net.on("go")
def _on_msg_go(msg_value, msg_sender):
    print(msg_sender)
    print(msg_value)
