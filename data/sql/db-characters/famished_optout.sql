-- Famished: players who switched it off with .famished off (kept between sessions). A row = opted out; no row = Famished applies.
CREATE TABLE IF NOT EXISTS `famished_optout` (
    `guid` INT UNSIGNED NOT NULL COMMENT 'characters.guid',
    PRIMARY KEY (`guid`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;
