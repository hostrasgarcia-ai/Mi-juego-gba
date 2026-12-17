#include "bn_core.h"
#include "bn_keypad.h"
#include "bn_fixed.h"
#include "bn_algorithm.h"
#include "bn_sprite_ptr.h"
#include "bn_regular_bg_ptr.h"
#include "bn_sound_items.h"

#include "bn_sprite_items_hero.h"
#include "bn_regular_bg_items_background.h"

// Coordenadas del mundo: (0, 0) es el centro del fondo (512x256).
// Pantalla GBA: 240x160. x crece a la derecha, y crece hacia abajo.

namespace
{
    struct platform
    {
        int x1;
        int x2;
        int top;
    };

    // Plataformas (deben coincidir con lo dibujado en el fondo).
    constexpr platform platforms[] = {
        { -156, -76, 12 },
        {    4,   84, -8 },
        {  124,  204, -28 },
    };

    constexpr int ground_top = 48;       // altura del suelo
    constexpr int feet_offset = 30;      // distancia del centro del sprite a los pies
    constexpr int world_half_width = 256;
    constexpr int camera_limit = 136;    // 256 - 120

    constexpr bn::fixed gravity = 0.25;
    constexpr bn::fixed jump_speed = -5;
    constexpr bn::fixed move_speed = 1.5;

    // Cuadros de la hoja de sprites
    constexpr int frame_idle = 0;
    constexpr int frame_walk_first = 1;   // 1..4
    constexpr int walk_frames = 4;
    constexpr int frame_jump_up = 5;
    constexpr int frame_jump_mid = 6;
    constexpr int frame_jump_down = 7;
    constexpr int walk_wait = 6;          // updates entre cuadros
    constexpr int frame_attack_first = 8; // 8..11
    constexpr int attack_frames = 4;
    constexpr int attack_wait = 4;        // updates entre cuadros del ataque
}

int main()
{
    bn::core::init();

    bn::regular_bg_ptr bg = bn::regular_bg_items::background.create_bg(0, 0);
    bn::sprite_ptr hero = bn::sprite_items::hero.create_sprite(0, 0);
    hero.set_horizontal_flip(true);  // la hoja de sprites mira a la izquierda; empieza mirando a la derecha

    bn::fixed x = -200;
    bn::fixed feet_y = ground_top;
    bn::fixed vy = 0;
    bool on_ground = true;
    int walk_counter = 0;
    bool attacking = false;
    int attack_timer = 0;

    while(true)
    {
        // Movimiento horizontal
        bool moving = false;

        if(bn::keypad::left_held())
        {
            x -= move_speed;
            hero.set_horizontal_flip(false);
            moving = true;
        }
        else if(bn::keypad::right_held())
        {
            x += move_speed;
            hero.set_horizontal_flip(true);
            moving = true;
        }

        x = bn::clamp(x, bn::fixed(-world_half_width + 16), bn::fixed(world_half_width - 16));

        // Salto (botón B)
        if(bn::keypad::b_pressed() && on_ground)
        {
            vy = jump_speed;
            on_ground = false;
            bn::sound_items::jump.play();
        }

        // Ataque (botón A)
        if(bn::keypad::a_pressed() && ! attacking)
        {
            attacking = true;
            attack_timer = 0;
        }

        // Gravedad y colisiones (solo se aterriza cayendo)
        bn::fixed previous_feet_y = feet_y;
        vy += gravity;
        feet_y += vy;
        on_ground = false;

        if(vy >= 0)
        {
            int best_top = 100000;

            if(previous_feet_y <= ground_top && feet_y >= ground_top)
            {
                best_top = ground_top;
            }

            for(const platform& p : platforms)
            {
                if(x >= p.x1 && x <= p.x2 && previous_feet_y <= p.top && feet_y >= p.top)
                {
                    best_top = bn::min(best_top, p.top);
                }
            }

            if(best_top != 100000)
            {
                feet_y = best_top;
                vy = 0;
                on_ground = true;
            }
        }

        // Animación
        int frame = frame_idle;

        if(attacking)
        {
            frame = frame_attack_first + attack_timer / attack_wait;
            ++attack_timer;

            if(attack_timer >= attack_frames * attack_wait)
            {
                attacking = false;
            }
        }
        else if(! on_ground)
        {
            if(vy < -1)
            {
                frame = frame_jump_up;
            }
            else if(vy <= 1)
            {
                frame = frame_jump_mid;
            }
            else
            {
                frame = frame_jump_down;
            }

            walk_counter = 0;
        }
        else if(moving)
        {
            frame = frame_walk_first + (walk_counter / walk_wait) % walk_frames;
            ++walk_counter;
        }
        else
        {
            walk_counter = 0;
        }

        hero.set_tiles(bn::sprite_items::hero.tiles_item(), frame);

        // Cámara
        bn::fixed camera_x = bn::clamp(x, bn::fixed(-camera_limit), bn::fixed(camera_limit));
        bg.set_x(-camera_x);
        hero.set_position(x - camera_x, feet_y - feet_offset);

        bn::core::update();
    }
}
