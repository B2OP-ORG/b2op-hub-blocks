import hub


@hub.buttons.on("left")
def _on_btn_left():
    print("<--")


@hub.buttons.on("right")
def _on_btn_right():
    print("-->")
