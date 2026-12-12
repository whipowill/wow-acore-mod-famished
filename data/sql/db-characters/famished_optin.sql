-- Famished: players who switched it on with .famished on, when Famished.DefaultOn = 0 (kept between sessions). A row = on; no row = off.
CREATE TABLE IF NOT EXISTS `famished_optin` (
    `guid` INT UNSIGNED NOT NULL COMMENT 'characters.guid',
    PRIMARY KEY (`guid`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;
