#pragma once

class MenuSelection {
public:
    int game() const { return game_; }
    bool demo() const { return demo_; }

    bool update(int count, bool connected, bool active, int vertical, int horizontal, bool confirm) {
        if (!connected) armed_ = false;
        if (connected && !active) armed_ = true;

        if (armed_ && vertical && vertical != previousVertical_)
            game_ = (game_ + vertical + count) % count;
        if (armed_ && horizontal && horizontal != previousHorizontal_)
            demo_ = horizontal > 0;

        const bool launch = armed_ && confirm && !previousConfirm_;
        previousVertical_ = vertical;
        previousHorizontal_ = horizontal;
        previousConfirm_ = confirm;
        return launch;
    }

private:
    int game_ = 0;
    int previousVertical_ = 0, previousHorizontal_ = 0;
    bool demo_ = false, armed_ = false, previousConfirm_ = false;
};
