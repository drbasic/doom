#pragma once

#include "visual_effects.h"

class MenuSelection {
public:
    enum class Page { Games, Effects, Animation };
    enum class Action { None, LaunchGame, OpenUpdate, StartEffect, AnimationLeft, AnimationRight, AnimationUp };

    int game() const { return game_; }
    bool demo() const { return demo_; }
    int effectOption() const { return effectOption_; }
    Page page() const { return page_; }

    void showEffects(int gameCount) {
        game_ = gameCount;
        page_ = Page::Effects;
    }

    void showGames() { page_ = Page::Games; }

    void showAnimation(int gameCount, int option) {
        game_ = gameCount;
        effectOption_ = option;
        page_ = Page::Animation;
    }

    Action update(int gameCount, bool connected, int vertical, int horizontal,
                  bool confirm, bool back, bool canStart) {
        if (!connected) armed_ = false;
        if (connected && !vertical && !horizontal && !confirm && !back) armed_ = true;

        const int move = armed_ && vertical != previousVertical_ ? vertical : 0;
        const bool mode = armed_ && horizontal && horizontal != previousHorizontal_;
        const bool confirmPressed = armed_ && confirm && !previousConfirm_;
        const bool launch = confirmPressed && canStart;
        const bool cancel = connected && back && !previousBack_;
        previousVertical_ = vertical;
        previousHorizontal_ = horizontal;
        previousConfirm_ = confirm;
        previousBack_ = back;

        if (cancel || (page_ == Page::Animation && confirmPressed)) {
            if (page_ == Page::Animation) page_ = Page::Effects;
            else if (page_ == Page::Effects) page_ = Page::Games;
            return Action::None;
        }
        if (page_ == Page::Games) {
            game_ = (game_ + move + gameCount + 2) % (gameCount + 2);
            if (mode && game_ < gameCount) demo_ = horizontal > 0;
            if (launch && game_ == gameCount) showEffects(gameCount);
            else if (launch && game_ == gameCount + 1) return Action::OpenUpdate;
            else if (launch) return Action::LaunchGame;
        } else if (page_ == Page::Effects) {
            effectOption_ = (effectOption_ + move + EffectOptions) % EffectOptions;
            if (launch) return Action::StartEffect;
        } else if (mode) {
            return horizontal < 0 ? Action::AnimationLeft : Action::AnimationRight;
        } else if (move < 0) {
            return Action::AnimationUp;
        }
        return Action::None;
    }

private:
    int game_ = 0, effectOption_ = 0;
    Page page_ = Page::Games;
    int previousVertical_ = 0, previousHorizontal_ = 0;
    bool demo_ = false, armed_ = false, previousConfirm_ = false, previousBack_ = false;
};
