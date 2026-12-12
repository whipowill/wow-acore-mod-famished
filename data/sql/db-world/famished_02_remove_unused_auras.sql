-- Famished no longer uses its own auras (Hungry is the stock Resurrection Sickness, thirst is gone): remove the two hidden spells from famished_01.
DELETE FROM `spell_dbc` WHERE `ID` IN (89511,89512);
