-- mod-restrict-gold: the Realm IRS agent and its spawns.
-- Safe to run again: every row is deleted before it is inserted.
-- IDs used: creature_template 9500000, npc_text 9500000, creature guids 9500000-9500011.

SET @ENTRY := 9500000;
SET @TEXT  := 9500000;

DELETE FROM `creature_template` WHERE `entry` = @ENTRY;
INSERT INTO `creature_template`
    (`entry`, `name`, `subname`, `IconName`, `gossip_menu_id`, `minlevel`, `maxlevel`, `exp`, `faction`, `npcflag`,
     `speed_walk`, `speed_run`, `detection_range`, `rank`, `DamageModifier`, `BaseAttackTime`, `RangeAttackTime`,
     `unit_class`, `unit_flags`, `unit_flags2`, `type`, `type_flags`, `AIName`, `MovementType`, `HoverHeight`,
     `HealthModifier`, `ManaModifier`, `ArmorModifier`, `ExperienceModifier`, `RegenHealth`, `flags_extra`, `ScriptName`)
VALUES
    (@ENTRY, 'Revenue Agent', 'Realm IRS', NULL, 0, 80, 80, 2, 35, 1,
     1, 1.14286, 18, 0, 1, 2000, 2000,
     1, 770, 2048, 7, 0, '', 0, 1,
     10, 1, 1, 1, 1, 2, 'npc_restrict_gold_irs');

DELETE FROM `creature_template_model` WHERE `CreatureID` = @ENTRY;
INSERT INTO `creature_template_model` (`CreatureID`, `Idx`, `CreatureDisplayID`, `DisplayScale`, `Probability`, `VerifiedBuild`)
VALUES (@ENTRY, 0, 7160, 1, 1, 0);

DELETE FROM `npc_text` WHERE `ID` = @TEXT;
INSERT INTO `npc_text` (`ID`, `text0_0`, `text0_1`, `Probability0`)
VALUES (@TEXT,
    'The Realm IRS takes its share of all gold traded between characters. Every copper goes into the realm treasury.',
    'The Realm IRS takes its share of all gold traded between characters. Every copper goes into the realm treasury.',
    1);

-- One agent in front of a bank in each capital, placed a few yards in front of
-- one of the bankers and facing the same way. Move one in game with .npc move.
DELETE FROM `creature` WHERE `guid` BETWEEN 9500000 AND 9500011;
INSERT INTO `creature`
    (`guid`, `id`, `map`, `spawnMask`, `phaseMask`, `position_x`, `position_y`, `position_z`, `orientation`,
     `spawntimesecs`, `wander_distance`, `MovementType`, `Comment`)
VALUES
    (9500000, 9500000, 0, 1, 1, -8931.23, 615.11, 99.61, 0.454, 300, 0, 0, 'mod-restrict-gold: Stormwind'),
    (9500001, 9500000, 0, 1, 1, -4889.32, -994.04, 504.02, 2.234, 300, 0, 0, 'mod-restrict-gold: Ironforge'),
    (9500002, 9500000, 0, 1, 1, 1587.01, 240.80, -52.06, 3.037, 300, 0, 0, 'mod-restrict-gold: Undercity'),
    (9500003, 9500000, 1, 1, 1, 9940.34, 2515.07, 1317.66, 4.328, 300, 0, 0, 'mod-restrict-gold: Darnassus'),
    (9500004, 9500000, 1, 1, 1, -1258.73, 26.47, 128.27, 1.728, 300, 0, 0, 'mod-restrict-gold: Thunder Bluff'),
    (9500005, 9500000, 1, 1, 1, 1623.02, -4377.38, 12.06, 3.438, 300, 0, 0, 'mod-restrict-gold: Orgrimmar'),
    (9500006, 9500000, 530, 1, 1, -3919.51, -11549.17, -150.04, 4.588, 300, 0, 0, 'mod-restrict-gold: The Exodar'),
    (9500007, 9500000, 530, 1, 1, 9525.23, -7217.32, 16.21, 1.571, 300, 0, 0, 'mod-restrict-gold: Silvermoon, Bazaar bank'),
    (9500008, 9500000, 530, 1, 1, 9804.04, -7488.25, 13.64, 3.159, 300, 0, 0, 'mod-restrict-gold: Silvermoon, Royal Exchange bank'),
    (9500009, 9500000, 530, 1, 1, -2004.83, 5350.13, -9.27, 3.526, 300, 0, 0, 'mod-restrict-gold: Shattrath, Aldor bank'),
    (9500010, 9500000, 530, 1, 1, -1716.66, 5491.48, -9.72, 0.367, 300, 0, 0, 'mod-restrict-gold: Shattrath, Scryer bank'),
    (9500011, 9500000, 571, 1, 1, 5980.35, 608.65, 651.26, 2.793, 300, 0, 0, 'mod-restrict-gold: Dalaran, south bank');
